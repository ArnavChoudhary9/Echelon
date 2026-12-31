#pragma once

/**
 * @file SceneRuntime.hpp
 * @brief Runs a scene: a variable update every Tick and a fixed update at 60 Hz. The editor's Play
 *        (and later the standalone runner) only calls this.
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
        // What runs each frame; scripts go here (v0.2.0 step 3).
        virtual void Update(float /*dt*/) {}
        virtual void FixedUpdate() {}

    private:
        Ref<Scene> m_Scene;
        float m_Accumulator   = 0.0f;
        bool  m_Paused        = false;
        bool  m_StepRequested = false;
    };

} // namespace Echelon
