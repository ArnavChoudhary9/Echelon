#include "ScriptEngine.hpp"
#include "ScriptBindings.hpp"

#include <angelscript.h>

#include <cassert>
#include <vector>

namespace Echelon {
    namespace {
        constexpr asPWORD kMaxStackBytes = 1024 * 1024;
        constexpr asPWORD kMaxCallDepth = 256;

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
        RegisterScriptBindings(m_Engine);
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
                // Never the last reference: the collector holds one too.
                m_Engine->ReleaseScriptObject(handle, m_Engine->GetTypeInfoById(typeId));
                handle = nullptr;
                if (child && garbage(child)) pending.push_back(child);
            }
        }
        module.Discard();
    }

    // Two things AngelScript compiles that can use freed memory, so neither is allowed:
    //  - a returned reference: `Transform& f(Entity e) { return e.transform; }` points into a freed parameter;
    //  - a destructor: one that clears the last handle to its own object frees it twice.
    bool ScriptEngine::Refuses(asIScriptModule& module) {
        const auto check = [this](asIScriptFunction* function) {
            asDWORD flags = 0;
            function->GetReturnTypeId(&flags);
            if (!(flags & asTM_INOUTREF)) return false;
            const char* section = nullptr;
            int line = 0;
            function->GetDeclaredAt(&section, &line, nullptr);
            if (!m_Error.empty()) m_Error += '\n';
            m_Error += Line(section, line, (std::string("Scripts can't return a reference: ")
                                           + function->GetDeclaration()).c_str());
            return true;
        };

        bool refused = false;
        for (asUINT i = 0; i < module.GetFunctionCount(); ++i)
            refused |= check(module.GetFunctionByIndex(i));
        for (asUINT i = 0; i < module.GetObjectTypeCount(); ++i) {
            asITypeInfo* type = module.GetObjectTypeByIndex(i);
            for (asUINT m = 0; m < type->GetMethodCount(); ++m)
                refused |= check(type->GetMethodByIndex(m, false));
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
        // A lambda is in neither list, but needs a funcdef. All of them are the engine's.
        for (asUINT i = 0; i < m_Engine->GetFuncdefCount(); ++i) {
            asITypeInfo* funcdef = m_Engine->GetFuncdefByIndex(i);
            if (funcdef->GetModule() == &module)
                refused |= check(funcdef->GetFuncdefSignature());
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

        ScriptEntity self{ entity.GetScene(), static_cast<entt::entity>(entity) };
        asIScriptContext* context = m_Engine->RequestContext();
        context->Prepare(target);
        context->SetArgObject(0, &self);
        context->SetArgFloat(1, dt);
        const int result = context->Execute();
        if (result == asEXECUTION_EXCEPTION) {
            const char* section = nullptr;
            const int line = context->GetExceptionLineNumber(nullptr, &section);
            m_Error = Line(section, line, context->GetExceptionString());
        }
        m_Engine->ReturnContext(context);
        return result == asEXECUTION_FINISHED;
    }
}
