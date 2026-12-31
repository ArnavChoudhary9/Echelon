#include "ScriptEngine.hpp"
#include "ScriptBindings.hpp"

#include <angelscript.h>

#include <cassert>

namespace Echelon {
    namespace {
        constexpr asPWORD kMaxStackBytes = 1024 * 1024;
        constexpr asPWORD kMaxCallDepth = 256;
        // A destructor that makes another object nests on the native stack, without end.
        constexpr int kMaxNestedContexts = 8;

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
        RegisterScriptBindings(m_Engine);
    }

    ScriptEngine::~ScriptEngine() {
        m_Engine->ShutDownAndRelease();
    }

    asIScriptContext* ScriptEngine::RequestContext(asIScriptEngine* engine, void* self) {
        ScriptEngine& scripts = *static_cast<ScriptEngine*>(self);
        if (scripts.m_Depth >= kMaxNestedContexts) return nullptr;
        asIScriptContext* context = engine->CreateContext();
        context->SetLineCallback(asFUNCTION(OnLine), &scripts, asCALL_CDECL);
        // Nested runs share the outer one's time.
        if (scripts.m_Depth++ == 0)
            scripts.m_Deadline = std::chrono::steady_clock::now() + scripts.m_TimeLimit;
        return context;
    }

    void ScriptEngine::ReturnContext(asIScriptEngine*, asIScriptContext* context, void* self) {
        context->Release();   // may run destructors, so the depth drops after it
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
        asIScriptModule* module = m_Engine->GetModule(name.c_str(), asGM_ALWAYS_CREATE);
        module->AddScriptSection(name.c_str(), code.c_str(), code.size());
        if (module->Build() >= 0) return true;
        module->Discard();
        return false;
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
        // m_Error is also set when a nested run (a destructor) was stopped.
        return result == asEXECUTION_FINISHED && m_Error.empty();
    }
}
