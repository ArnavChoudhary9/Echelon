#include "ScriptEngine.hpp"
#include "ScriptBindings.hpp"

#include <angelscript.h>

#include <algorithm>
#include <cassert>
#include <string_view>
#include <cctype>
#include <vector>

namespace Echelon {
    namespace {
        constexpr asPWORD kMaxStackBytes = 1024 * 1024;
        constexpr asPWORD kMaxCallDepth = 256;
        // AngelScript's parser and compiler recurse: a Debug build segfaults near 2000 brackets.
        constexpr int kMaxSourceNesting = 256;

        std::string Line(const char* section, int line, const char* message) {
            return std::string(section ? section : "?") + ":" + std::to_string(line) + ": " + message;
        }

        void OnMessage(const asSMessageInfo* message, void* error) {
            if (message->type != asMSGTYPE_ERROR) return;
            std::string& out = *static_cast<std::string*>(error);
            if (!out.empty()) out += '\n';
            out += Line(message->section, message->row, message->message);
        }
    }

    ScriptEngine::ScriptEngine() : m_Engine(asCreateScriptEngine()) {
        assert(m_Engine);
        m_Engine->SetMessageCallback(asFUNCTION(OnMessage), &m_Error, asCALL_CDECL);
        m_Engine->SetEngineProperty(asEP_MAX_STACK_SIZE, kMaxStackBytes);
        m_Engine->SetEngineProperty(asEP_MAX_CALL_STACK_SIZE, kMaxCallDepth);
        m_Engine->SetContextCallbacks(RequestContext, ReturnContext, this);
        // No script code may run before Build has checked what was compiled.
        m_Engine->SetEngineProperty(asEP_INIT_GLOBAL_VARS_AFTER_BUILD, false);
        // Only the engine's own properties: AngelScript's compiler frees a temporary twice when a
        // script-declared one on a temporary object goes to an `&out` parameter.
        m_Engine->SetEngineProperty(asEP_PROPERTY_ACCESSOR_MODE, 1);
        RegisterScriptBindings(m_Engine, m_State);
        [[maybe_unused]] const int self = m_Engine->RegisterGlobalProperty("const Entity entity", &m_Self);
        assert(self >= 0);
    }

    ScriptEngine::~ScriptEngine() {
        while (m_Engine->GetModuleCount() > 0)
            Discard(*m_Engine->GetModuleByIndex(0));
        m_Engine->ShutDownAndRelease();
    }

    asIScriptContext* ScriptEngine::RequestContext(asIScriptEngine* engine, void* self) {
        ScriptEngine& scripts = *static_cast<ScriptEngine*>(self);
        asIScriptContext* context = engine->CreateContext();
        context->SetLineCallback(asFUNCTION(OnLine), &scripts, asCALL_CDECL);
        // Nested runs share the outer one's time.
        if (scripts.m_Depth++ == 0)
            scripts.m_Deadline = std::chrono::steady_clock::now() + scripts.m_TimeLimit;
        return context;
    }

    void ScriptEngine::ReturnContext(asIScriptEngine*, asIScriptContext* context, void* self) {
        context->Release();
        --static_cast<ScriptEngine*>(self)->m_Depth;
    }

    void ScriptEngine::OnLine(asIScriptContext* context, ScriptEngine* self) {
        if (std::chrono::steady_clock::now() < self->m_Deadline) return;
        const char* section = nullptr;
        const int line = context->GetLineNumber(0, nullptr, &section);
        if (!self->m_Error.empty()) self->m_Error += '\n';
        self->m_Error += Line(section, line, "Script ran too long");
        context->Abort();   // unlike an exception, a script can't catch this
    }

    bool ScriptEngine::Build(const std::string& name, const std::string& code) {
        m_Error.clear();
        if (asIScriptModule* old = m_Engine->GetModule(name.c_str())) Discard(*old);
        if (RefusesSource(name, code)) return false;
        asIScriptModule* module = m_Engine->GetModule(name.c_str(), asGM_ALWAYS_CREATE);
        module->AddScriptSection(name.c_str(), code.c_str(), code.size());
        if (module->Build() >= 0 && !Refuses(*module) && module->ResetGlobalVars() >= 0)
            return true;
        Discard(*module);
        return false;
    }

    // Discarding collects garbage, outside any context and so outside the time limit. AngelScript
    // frees a chain of objects (a linked list) a few per pass over all of them: 40000 nodes took
    // 30 s. So first clear the handles of this module's objects and of those already dropped.
    // shortcut: a dropped chain of another module linked through delegates is still slow.
    void ScriptEngine::Discard(asIScriptModule& module) {
        const auto garbage = [](asIScriptObject* object) {
            object->AddRef();
            return object->Release() == 1;   // only the collector's reference is left
        };
        // A detection pass the engine left half done holds references of its own.
        m_Engine->GarbageCollect(asGC_FULL_CYCLE | asGC_DETECT_GARBAGE);
        std::vector<asIScriptObject*> pending;
        void* found = nullptr;
        asITypeInfo* type = nullptr;
        for (asUINT i = 0; m_Engine->GetObjectInGC(i, nullptr, &found, &type) >= 0; ++i) {
            if (!(type->GetFlags() & asOBJ_SCRIPT_OBJECT)) continue;
            asIScriptObject* object = static_cast<asIScriptObject*>(found);
            if (type->GetModule() == &module || garbage(object)) pending.push_back(object);
        }

        // An object may be listed twice; its handles are null the second time.
        while (!pending.empty()) {
            asIScriptObject* object = pending.back();
            pending.pop_back();
            for (asUINT p = 0; p < object->GetPropertyCount(); ++p) {
                const int typeId = object->GetPropertyTypeId(p);
                if (!(typeId & asTYPEID_OBJHANDLE)) continue;
                void*& handle = *static_cast<void**>(object->GetAddressOfProperty(p));
                if (!handle) continue;
                asIScriptObject* child = (typeId & asTYPEID_SCRIPTOBJECT) ? static_cast<asIScriptObject*>(handle) : nullptr;
                // A class that can't form a cycle is not in the collector, so this may free it.
                if (child && !(child->GetObjectType()->GetFlags() & asOBJ_GC)) child = nullptr;
                m_Engine->ReleaseScriptObject(handle, m_Engine->GetTypeInfoById(typeId));
                handle = nullptr;
                if (child && garbage(child)) pending.push_back(child);
            }
        }
        module.Discard();
    }

    // What must not reach the compiler, found by its tokens so strings and comments don't count:
    //  - deep nesting. It over-counts rather than model the grammar: open brackets, plus the
    //    operators and `if`/`for`/`while`/`do` of the unfinished statement, plus every `else` of the
    //    open blocks (an else-if chain nests one level per link);
    //  - `&out`: AngelScript frees a temporary twice for `f(Transform().position)`;
    //  - calls to two functions of the string add-on;
    //  - mixins.
    bool ScriptEngine::RefusesSource(const std::string& name, const std::string& code) {
        struct Level { int Chain = 0; int Elses = 0; };
        std::vector<Level> levels(1);
        int depth = 0, line = 1;
        bool closedBrace = false;
        std::string previous;
        for (size_t at = 0; at < code.size();) {
            asUINT length = 0;
            const asETokenClass kind = m_Engine->ParseToken(code.data() + at, code.size() - at, &length);
            if (length == 0) length = 1;
            const std::string token = code.substr(at, length);
            at += length;
            const int tokenLine = line;
            line += static_cast<int>(std::count(token.begin(), token.end(), '\n'));
            if (kind == asTC_WHITESPACE || kind == asTC_COMMENT) continue;

            const auto endChain = [&] {
                depth -= levels.back().Chain;
                levels.back().Chain = 0;
            };
            const bool word = std::isalpha(static_cast<unsigned char>(token[0])) || token[0] == '_';
            const bool wordOperator = token == "and" || token == "or" || token == "xor" || token == "is";
            // A `}` ends a statement unless the expression goes on with an operator.
            if (closedBrace && ((word && !wordOperator) || token == "{" || token == "}")) endChain();
            closedBrace = token == "}";

            if (token == "{" || token == "(" || token == "[") {
                levels.emplace_back();
                ++depth;
            } else if (token == "}" || token == ")" || token == "]") {
                if (levels.size() > 1) {
                    depth -= 1 + levels.back().Chain + levels.back().Elses;
                    levels.pop_back();
                }
            } else if (token == ";" || token == ",") {
                endChain();
            } else if (token == "else") {
                ++levels.back().Elses;
                ++depth;
            } else if (kind == asTC_KEYWORD && (!word || token == "if" || token == "for" || token == "foreach" ||
                                                token == "while" || token == "do" || token == "not" || wordOperator)) {
                ++levels.back().Chain;
                ++depth;
            }

            if (depth > kMaxSourceNesting) {
                m_Error = Line(name.c_str(), tokenLine, "Code is nested too deeply");
                return true;
            }
            if (token == "out" && previous == "&") {
                m_Error = Line(name.c_str(), tokenLine, "Scripts can't declare `&out` parameters: return the value instead");
                return true;
            }
            // The string add-on's: `scan` takes `?&out`, and `regexFind` runs std::regex, which
            // overflows the native stack on long input.
            if (token == "(" && (previous == "scan" || previous == "regexFind")) {
                m_Error = Line(name.c_str(), tokenLine, ("Scripts can't call `" + previous + "`").c_str());
                return true;
            }
            // AngelScript's compiler segfaults on a mixin whose `opAssign` takes the class including it.
            if (word && previous == "mixin") {
                m_Error = Line(name.c_str(), tokenLine, "Scripts can't declare a `mixin`");
                return true;
            }
            previous = token;
        }
        return false;
    }

    // What AngelScript compiles that can use freed memory, so none is allowed:
    //  - a returned reference: `Transform& f(Entity e) { return e.transform; }` points into a freed parameter;
    //  - a `T&` or `const T&` parameter: the caller does not keep the object alive, so
    //    `@global = null` inside `f(global)` frees what the parameter points at (`&in` copies, and is fine);
    //  - a destructor: one that clears the last handle to its own object frees it twice;
    //  - `opAssign` or a copy constructor: `W c = w;` frees `w` if a member's copy clears the handle, and
    //    with `C(C@)` passing a `C` by value frees it even without that.
    bool ScriptEngine::Refuses(asIScriptModule& module) {
        bool refused = false;
        // Every function the engine holds, as no narrower list has lambdas and funcdefs. Nothing
        // refused survives a Build, so whatever is found here is from this one.
        for (int id = 0; id <= m_Engine->GetLastFunctionId(); ++id) {
            asIScriptFunction* function = m_Engine->GetFunctionById(id);
            if (!function) continue;
            const asEFuncType kind = function->GetFuncType();
            if (kind != asFUNC_SCRIPT && kind != asFUNC_FUNCDEF && kind != asFUNC_INTERFACE) continue;
            const char* section = nullptr;
            int line = 0;
            function->GetDeclaredAt(&section, &line, nullptr);
            // A script function on line 0 is the compiler's own, such as a copy constructor taking `const T&`.
            if (kind == asFUNC_SCRIPT && line == 0) continue;

            const char* problem = nullptr;
            asDWORD flags = 0;
            function->GetReturnTypeId(&flags);
            if (flags & asTM_INOUTREF) problem = "Scripts can't return a reference: ";
            for (asUINT p = 0; p < function->GetParamCount(); ++p) {
                function->GetParam(p, nullptr, &flags);
                if ((flags & asTM_INOUTREF) == asTM_INOUTREF)
                    problem = "Scripts can't take a parameter by `&`, only by `&in`, value or `@`: ";
            }
            if (!problem) continue;
            if (!m_Error.empty()) m_Error += '\n';
            m_Error += Line(section ? section : module.GetName(), line,
                            (std::string(problem) + function->GetDeclaration()).c_str());
            refused = true;
        }

        for (asUINT i = 0; i < module.GetObjectTypeCount(); ++i) {
            asITypeInfo* type = module.GetObjectTypeByIndex(i);
            // Its objects would belong to several modules, and Discard clears a module's.
            if (type->GetFlags() & asOBJ_SHARED) {
                if (!m_Error.empty()) m_Error += '\n';
                m_Error += module.GetName() + std::string(": Scripts can't declare `shared` classes: ") + type->GetName();
                refused = true;
            }
            // The compiler's own copies call these on a member without keeping the source alive.
            const auto refuseCopy = [&](asIScriptFunction* function) {
                const char* section = nullptr;
                int line = 0;
                function->GetDeclaredAt(&section, &line, nullptr);
                if (line == 0) return;   // the compiler's own
                if (!m_Error.empty()) m_Error += '\n';
                m_Error += Line(section, line, (std::string("Scripts can't declare `opAssign` or a copy constructor: ")
                                               + function->GetDeclaration()).c_str());
                refused = true;
            };
            for (asUINT m = 0; m < type->GetMethodCount(); ++m) {
                asIScriptFunction* method = type->GetMethodByIndex(m, false);
                if (std::string_view(method->GetName()) == "opAssign") refuseCopy(method);
            }
            // A constructor taking only its own class, `&` or `@`, is a copy constructor to AngelScript.
            for (asUINT f = 0; f < type->GetFactoryCount(); ++f) {
                asIScriptFunction* factory = type->GetFactoryByIndex(f);
                int parameter = 0;
                if (factory->GetParamCount() == 1 && factory->GetParam(0, &parameter) >= 0 &&
                    (parameter & ~(asTYPEID_HANDLETOCONST | asTYPEID_OBJHANDLE)) == type->GetTypeId())
                    refuseCopy(factory);
            }
            // Listed only when the class declares `~`.
            for (asUINT b = 0; b < type->GetBehaviourCount(); ++b) {
                asEBehaviours behaviour;
                asIScriptFunction* function = type->GetBehaviourByIndex(b, &behaviour);
                if (behaviour != asBEHAVE_DESTRUCT) continue;
                const char* section = nullptr;
                int line = 0;
                function->GetDeclaredAt(&section, &line, nullptr);
                if (!m_Error.empty()) m_Error += '\n';
                m_Error += Line(section, line, (std::string("Scripts can't declare a destructor: ~")
                                               + type->GetName()).c_str());
                refused = true;
            }
        }
        return refused;
    }

    bool ScriptEngine::Call(const std::string& module, const std::string& function, const Entity& entity, float dt) {
        m_Error.clear();
        asIScriptModule* built = m_Engine->GetModule(module.c_str());
        asIScriptFunction* target =
            built ? built->GetFunctionByDecl(("void " + function + "(Entity, float)").c_str()) : nullptr;
        if (!target) {
            m_Error = module + ": no function 'void " + function + "(Entity, float)'";
            return false;
        }

        asIScriptContext* context = m_Engine->RequestContext();
        context->Prepare(target);
        ScriptEntity argument{ entity.GetScene(), static_cast<entt::entity>(entity) };
        context->SetArgObject(0, &argument);
        context->SetArgFloat(1, dt);
        const bool finished = Execute(context, entity);
        m_Engine->ReturnContext(context);
        return finished;
    }

    bool ScriptEngine::Execute(asIScriptContext* context, const Entity& self) {
        m_Self = { self.GetScene(), static_cast<entt::entity>(self) };
        const int result = context->Execute();
        m_Self = {};
        if (result == asEXECUTION_EXCEPTION) {
            const char* section = nullptr;
            const int line = context->GetExceptionLineNumber(nullptr, &section);
            m_Error = Line(section, line, context->GetExceptionString());
        }
        return result == asEXECUTION_FINISHED;
    }

    asITypeInfo* ScriptEngine::FindScriptClass(const std::string& module, const std::string& preferred) {
        m_Error.clear();
        asIScriptModule* built = m_Engine->GetModule(module.c_str());
        asITypeInfo* only = nullptr;
        int count = 0;
        for (asUINT i = 0; built && i < built->GetObjectTypeCount(); ++i) {
            asITypeInfo* type = built->GetObjectTypeByIndex(i);
            if (type->GetFactoryCount() == 0) continue;   // interfaces and abstract classes
            if (preferred == type->GetName()) return type;
            only = type;
            ++count;
        }
        if (count == 1) return only;
        m_Error = module + (count == 0 ? ": no class to run"
                                       : ": several classes, and none is called '" + preferred + "' like the file");
        return nullptr;
    }

    asIScriptObject* ScriptEngine::Create(asITypeInfo* type, const Entity& self) {
        m_Error.clear();
        // Not CreateScriptObject(): that loses the file and line of an exception.
        asIScriptFunction* factory = nullptr;
        for (asUINT i = 0; i < type->GetFactoryCount(); ++i)
            if (type->GetFactoryByIndex(i)->GetParamCount() == 0) factory = type->GetFactoryByIndex(i);
        if (!factory) {
            m_Error = type->GetModule()->GetName() + std::string(": '") + type->GetName() +
                      "' needs a constructor with no arguments";
            return nullptr;
        }
        asIScriptContext* context = m_Engine->RequestContext();
        context->Prepare(factory);
        asIScriptObject* object = nullptr;
        if (Execute(context, self)) {
            object = *static_cast<asIScriptObject**>(context->GetAddressOfReturnValue());
            object->AddRef();   // the context releases its own reference
        }
        m_Engine->ReturnContext(context);
        return object;
    }

    bool ScriptEngine::Invoke(asIScriptObject* object, asIScriptFunction* method, const Entity& self,
                              const std::function<void(asIScriptContext&)>& arguments) {
        m_Error.clear();
        asIScriptContext* context = m_Engine->RequestContext();
        context->Prepare(method);
        context->SetObject(object);
        if (arguments) arguments(*context);
        const bool finished = Execute(context, self);
        m_Engine->ReturnContext(context);
        return finished;
    }
}
