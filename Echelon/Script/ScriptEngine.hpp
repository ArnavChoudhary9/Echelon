#pragma once

/**
 * @file ScriptEngine.hpp
 * @brief AngelScript engine: bindings, compiling, and calls under a time and stack limit.
 */

#include "Core/Base.hpp"
#include "ECS/Entity.hpp"

#include <chrono>
#include <string>

class asIScriptEngine;
class asIScriptContext;
class asIScriptModule;

namespace Echelon {
    /**
     * @brief What scripts hold as `Entity` and `Transform`: never a component pointer.
     * The component is looked up on every access, because EnTT moves components.
     */
    struct ScriptEntity {
        WeakRef<Scene> Owner;
        entt::entity Handle{ entt::null };
    };

    /**
     * @brief Owns one AngelScript engine. Not thread safe.
     *
     * Rule for every function registered with it: never destroy an entity or remove a component
     * during the call (defer it). A script can hold `position` by reference within a statement.
     */
    class ENGINE_API ScriptEngine {
    public:
        ScriptEngine();
        ~ScriptEngine();
        ScriptEngine(const ScriptEngine&) = delete;
        ScriptEngine& operator=(const ScriptEngine&) = delete;

        /**
         * @brief Compile `code` as module `name`, replacing it. `name` is the file in errors.
         * Refused, because AngelScript gets them wrong: destructors, returned references, parameters
         * by `&` or `&out`, very deeply nested code and a few more (see Refuses and RefusesSource).
         */
        bool Build(const std::string& name, const std::string& code);

        /** @brief Run `void function(Entity, float)` of a built module. */
        bool Call(const std::string& module, const std::string& function, const Entity& entity, float dt);

        /** @brief "file:line: message" lines of the last failed Build or Call. */
        const std::string& GetError() const { return m_Error; }

        void SetTimeLimit(std::chrono::milliseconds limit) { m_TimeLimit = limit; }
        asIScriptEngine* GetNative() { return m_Engine; }

    private:
        // AngelScript takes a context from these for every run, its own ones (global
        // initialisers) included, so the limits cover all of them.
        static asIScriptContext* RequestContext(asIScriptEngine* engine, void* self);
        static void ReturnContext(asIScriptEngine* engine, asIScriptContext* context, void* self);
        bool RefusesSource(const std::string& name, const std::string& code);
        bool Refuses(asIScriptModule& module);
        void Discard(asIScriptModule& module);
        static void OnLine(asIScriptContext* context, ScriptEngine* self);

        asIScriptEngine* m_Engine = nullptr;
        std::string m_Error;
        std::chrono::milliseconds m_TimeLimit{ 100 };
        std::chrono::steady_clock::time_point m_Deadline;
        int m_Depth = 0;
    };
}
