#pragma once

/**
 * @file ScriptRuntime.hpp
 * @brief The SceneRuntime that runs the scripts of a scene's ScriptComponents.
 *
 * Start compiles each script once and constructs one object per ScriptComponent entry; OnStart runs
 * at the next Tick. A script that does not compile stays off. An error in a running script is logged
 * with file and line and pauses the run after the Tick; the script is called again after Resume.
 *
 * Input: scripts read keys, buttons and mouse movement only while the host has input enabled and the
 * window has focus. The cursor mode they ask for applies only then; it is released on Esc, Pause
 * (error pause too), Stop, or when input closes. After Esc or a lost window focus it is taken again
 * only when the host calls CaptureCursor() (or a new run starts): input reopening, as when a dialog
 * closes, does not.
 */

#include "Core/Base.hpp"
#include "Platform/Input.hpp"
#include "Scene/SceneRuntime.hpp"
#include "Script/ScriptEngine.hpp"

#include <optional>
#include <vector>

namespace Echelon {

    class ENGINE_API ScriptRuntime : public SceneRuntime {
    public:
        ~ScriptRuntime() override { Stop(); }

        /** @brief The editor: while the viewport has focus. A runner: always. */
        void SetInputEnabled(bool enabled) { m_InputEnabled = enabled; RefreshInput(); }
        /** @brief Take the cursor back: the host saw a click in the game's picture. */
        void CaptureCursor() { m_CursorReleased = false; ApplyCursor(); }
        /** @brief What the cursor is now, not what a script asked for. */
        CursorMode GetCursorMode() const { return m_Cursor; }

    protected:
        void Started() override;
        void Stopping() override;
        void BeginTick() override;
        void Update(float dt) override;
        void FixedUpdate() override;
        void PauseChanged() override;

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
        void RefreshInput();
        void ApplyCursor();
        void SetCursor(CursorMode mode);

        Scope<ScriptEngine>   m_Scripts;     // one per run, so no script state outlives it
        std::vector<Instance> m_Instances;

        bool       m_InputEnabled   = false;   // the host's; outlives a run
        bool       m_InputOpen      = false;
        bool       m_CursorReleased = false;   // by Esc or a lost focus
        CursorMode m_Cursor         = CursorMode::Normal;
        std::optional<glm::vec2> m_LastMouse;  // none: the next delta is zero
        bool       m_CursorMoved    = false;   // by a mode change: don't measure from the next sample
        double     m_Elapsed        = 0.0;
    };

} // namespace Echelon
