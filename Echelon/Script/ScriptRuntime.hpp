#pragma once

/**
 * @file ScriptRuntime.hpp
 * @brief The SceneRuntime that runs the scripts of a scene's ScriptComponents.
 *
 * Start compiles each script once and constructs one object per ScriptComponent entry; OnStart runs
 * at the next Tick. A script that does not compile stays off. An error in a running script is logged
 * with file and line and pauses the run after the Tick; the script is called again after Resume.
 */

#include "Core/Base.hpp"
#include "Scene/SceneRuntime.hpp"
#include "Script/ScriptEngine.hpp"

#include <vector>

namespace Echelon {

    class ENGINE_API ScriptRuntime : public SceneRuntime {
    public:
        ~ScriptRuntime() override { Stop(); }

    protected:
        void Started() override;
        void Stopping() override;
        void BeginTick() override;
        void Update(float dt) override;
        void FixedUpdate() override;

    private:
        enum Callback { OnStart, OnUpdate, OnFixedUpdate, OnDestroy, CallbackCount };

        struct Instance {
            entt::entity       Owner{ entt::null };
            asIScriptObject*   Object = nullptr;
            asIScriptFunction* Methods[CallbackCount] = {};
            bool               Started = false;
            bool               Failed  = false;   ///< not called again until the next Tick
        };

        void Run(Instance& instance, Callback callback, const float* dt = nullptr);

        Scope<ScriptEngine>   m_Scripts;     // one per run, so no script state outlives it
        std::vector<Instance> m_Instances;
    };

} // namespace Echelon
