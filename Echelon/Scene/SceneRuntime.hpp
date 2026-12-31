#pragma once

/**
 * @file SceneRuntime.hpp
 * @brief Runs a scene: a variable update every Tick and a fixed update at 60 Hz. The editor's Play
 *        and the standalone runner drive it through ScriptRuntime.
 */

#include "Core/Base.hpp"

namespace Echelon {

    class Scene;
    struct RenderView;

    /**
     * @brief Set the view and projection of @p view from the scene's Primary camera, in world space.
     * @return false (view untouched) when there is none.
     */
    bool GetPrimaryCameraView(Scene& scene, RenderView& view);

    /** @brief Give every camera of @p scene without a fixed aspect that of a @p width x @p height picture. */
    void SetSceneViewportSize(Scene& scene, uint32_t width, uint32_t height);

    class SceneRuntime {
    public:
        static constexpr float kFixedStep     = 1.0f / 60.0f;
        static constexpr int   kMaxFixedSteps = 5;      ///< catch-up steps in one Tick
        static constexpr float kMaxDelta      = 0.1f;   ///< most that Update is given

        virtual ~SceneRuntime() = default;

        /** @brief Run @p scene (stopping any earlier one); it is changed in place. */
        void Start(const Ref<Scene>& scene);
        /** @brief Advance by one frame: the fixed updates that are due, then one Update. */
        void Tick(float dt);
        /** @brief Release the scene. Safe to call when not running. */
        void Stop();

        void SetPaused(bool paused);
        /** @brief While paused: the next Tick runs one fixed update and one Update of kFixedStep. */
        void Step() { m_StepRequested = m_Paused; }

        bool IsRunning() const { return m_Scene != nullptr; }
        bool IsPaused() const { return m_Paused; }

    protected:
        // What runs; see ScriptRuntime. Stopping() comes while the scene is still held.
        virtual void Started() {}
        virtual void Stopping() {}
        virtual void BetweenTicks() {}   ///< every Tick of a run, paused ones too
        virtual void BeginTick(float /*dt*/) {}   ///< before the fixed updates of a Tick that runs, with Update's dt
        virtual void Update(float /*dt*/) {}
        virtual void FixedUpdate() {}
        virtual void PauseChanged() {}   ///< an error pause comes through here too

        const Ref<Scene>& GetScene() const { return m_Scene; }
        /** @brief Pause once the current Tick (or the next one) is done, not in the middle of it. */
        void RequestPause() { m_PauseRequested = true; }

    private:
        Ref<Scene> m_Scene;
        float m_Accumulator   = 0.0f;
        bool  m_Paused        = false;
        bool  m_StepRequested = false;
        bool  m_PauseRequested = false;
    };

} // namespace Echelon
