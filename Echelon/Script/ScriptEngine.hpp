#pragma once

/**
 * @file ScriptEngine.hpp
 * @brief AngelScript engine: bindings, compiling, and calls under a time and stack limit.
 */

#include "Core/Base.hpp"
#include "Core/UUID.hpp"
#include "ECS/Entity.hpp"

#include <glm/glm.hpp>

#include <chrono>
#include <functional>
#include <string>

class asIScriptEngine;
class asIScriptContext;
class asIScriptModule;
class asIScriptObject;
class asIScriptFunction;
class asITypeInfo;
struct asSMessageInfo;

namespace Echelon {
    class Material;

    /**
     * @brief What scripts hold as `Entity` and `Transform`: never a component pointer.
     * The component is looked up on every access, because EnTT moves components.
     */
    struct ScriptEntity {
        WeakRef<Scene> Owner;
        entt::entity Handle{ entt::null };
    };

    inline ScriptEntity ToScriptEntity(const Entity& entity) {
        return { entity.GetScene(), static_cast<entt::entity>(entity) };
    }

    /** @brief What scripts hold as `Mesh` and `Material`: an asset's handle, looked up on every access. */
    struct ScriptMesh     { UUID Handle = UUID::Null(); };
    struct ScriptMaterial { UUID Handle = UUID::Null(); };

    /**
     * @brief The run, as scripts reach it. An implementation must not run script code or destroy
     *        anything inside one of these calls: record the work and do it at a fixed point.
     */
    struct ScriptHost {
        virtual ScriptEntity Clone(const ScriptEntity& source) = 0;
        virtual void Destroy(const ScriptEntity& entity) = 0;
        virtual ScriptEntity Find(const std::string& name) = 0;
        virtual void SendEvent(const std::string& name, float value) = 0;
        virtual void Invoke(const std::string& method, float delay, float interval) = 0;   ///< interval < 0: once
        virtual void CancelInvoke(const std::string* method) = 0;                          ///< nullptr: all
        /** @brief Comes before every change to a shared material. false: refused, with a script exception. */
        virtual bool BeforeMaterialWrite(const Ref<Material>& material, const UUID& handle) = 0;

    protected:
        ~ScriptHost() = default;
    };

    class InputState;
    class InputActions;

    /** @brief What a run tells its scripts, and what they ask of it. All idle outside Play. */
    struct ScriptState {
        float     DeltaTime = 0.0f;
        float     Time      = 0.0f;      ///< seconds of Play, pauses left out
        glm::vec2 MouseDelta{ 0.0f };    ///< pixels since the last tick, +y down
        glm::vec2 MousePosition{ 0.0f }; ///< pixels from the picture's top-left
        glm::vec2 Scroll{ 0.0f };        ///< wheel steps in this tick, +y away from the user
        const InputState* Devices = nullptr;   ///< the run's; none outside Play
        const InputActions* Actions = nullptr;   ///< the run's; none outside Play
        bool      Input         = false; ///< keys and buttons read as up while false
        bool      CursorLocked  = false; ///< a request: see ScriptRuntime
        bool      CursorVisible = true;  ///< a request
        ScriptHost* Host        = nullptr;
    };

    /**
     * @brief Owns one AngelScript engine. Not thread safe.
     *
     * Scripts see the entity they run for as the global `entity`; it is invalid while globals are
     * initialised.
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
         * by `&` or `&out`, very deeply nested code and a few more (see RefusesSource, RefuseFunctions and RefuseTypes).
         */
        bool Build(const std::string& name, const std::string& code);

        /**
         * @brief Throw a built module away. It clears the handles inside the module's objects, so
         *        release those first. To keep one while building its replacement, rename it.
         */
        void Discard(asIScriptModule& module);

        /**
         * @brief The class of a built module that is the script: the only one that can be constructed,
         *        or the one called @p preferred. nullptr sets the error.
         */
        asITypeInfo* FindScriptClass(const std::string& module, const std::string& preferred);

        /** @brief Construct with no arguments, for @p self (may be invalid). Release() the result. */
        asIScriptObject* Create(asITypeInfo* type, const Entity& self);

        /** @brief Run a method of @p object, or a global function if it is nullptr; @p arguments sets
         *         the parameters, if there are any. */
        bool Invoke(asIScriptObject* object, asIScriptFunction* method, const Entity& self,
                    const std::function<void(asIScriptContext&)>& arguments = {});

        /** @brief "file:line: message" lines of the last failed call of one of the above. */
        const std::string& GetError() const { return m_Error; }

        void SetTimeLimit(std::chrono::milliseconds limit) { m_TimeLimit = limit; }
        ScriptState& GetState() { return m_State; }
        asIScriptEngine* GetNative() { return m_Engine; }

    private:
        // AngelScript takes a context from these for every run, its own ones (global
        // initialisers) included, so the limits cover all of them.
        static asIScriptContext* RequestContext(asIScriptEngine* engine, void* self);
        static void ReturnContext(asIScriptEngine* engine, asIScriptContext* context, void* self);
        bool RefusesSource(const std::string& name, const std::string& code);
        static void OnMessage(const asSMessageInfo* message, ScriptEngine* self);
        static void OnLine(asIScriptContext* context, ScriptEngine* self);
        bool Execute(asIScriptContext* context, const Entity& self);   // of a prepared context

        asIScriptEngine* m_Engine = nullptr;
        std::string m_Error;
        std::string m_Building;   // the module Build is compiling
        std::chrono::milliseconds m_TimeLimit{ 100 };
        std::chrono::steady_clock::time_point m_Deadline;
        int m_Depth = 0;
        ScriptEntity m_Self;   // the script global `entity`
        ScriptState  m_State;
    };
}
