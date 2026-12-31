#include "SceneRuntime.hpp"

#include "ECS/Components.hpp"
#include "Renderer/RendererAPI.hpp"
#include "Scene/Scene.hpp"

#include <algorithm>
#include <cmath>

namespace Echelon {

    bool GetPrimaryCameraView(Scene& scene, RenderView& view) {
        auto registry = scene.GetEntityRegistry().lock();
        if (!registry)
            return false;
        auto cameras = registry->view<CameraComponent, TransformComponent>();
        for (auto&& [entity, cc, tc] : cameras.each()) {
            if (!cc.Primary)
                continue;
            // TransformComponent is LOCAL — resolve the camera's world TRS so a camera
            // parented under a moving pivot renders from the right viewpoint (a root
            // camera decomposes back to its own transform).
            glm::vec3 wpos, wrot, wscale;
            Entity camEntity = scene.FindEntityByUUID(registry->get<IDComponent>(entity).ID);
            if (scene.GetWorldTRS(camEntity, wpos, wrot, wscale)) {
                cc.Cam.SetPosition(wpos);
                cc.Cam.SetRotation(wrot);
            } else {
                cc.Cam.SetPosition(tc.Position);
                cc.Cam.SetRotation(tc.Rotation);
            }
            view.View       = cc.Cam.GetViewMatrix();
            view.Projection = cc.Cam.GetProjectionMatrix();
            return true;
        }
        return false;
    }

    void SceneRuntime::Start(const Ref<Scene>& scene) {
        Stop();
        m_Scene = scene;
    }

    void SceneRuntime::Stop() {
        m_Scene         = nullptr;
        m_Accumulator   = 0.0f;
        m_Paused        = false;
        m_StepRequested = false;
    }

    void SceneRuntime::SetPaused(bool paused) {
        if (!m_Scene || paused == m_Paused)
            return;
        m_Paused        = paused;
        m_StepRequested = false;
        if (!paused)
            m_Accumulator = 0.0f;
    }

    void SceneRuntime::Tick(float dt) {
        if (!m_Scene)
            return;
        if (m_Paused) {
            if (!m_StepRequested)
                return;
            m_StepRequested = false;
            FixedUpdate();
            Update(kFixedStep);
            return;
        }

        m_Accumulator += dt;
        for (int i = 0; i < kMaxFixedSteps && m_Accumulator >= kFixedStep; ++i) {
            m_Accumulator -= kFixedStep;
            FixedUpdate();
        }
        // Drop what the cap left over, or one long frame is followed by several full ones.
        if (m_Accumulator >= kFixedStep)
            m_Accumulator = std::fmod(m_Accumulator, kFixedStep);
        Update(std::min(dt, kMaxDelta));
    }

} // namespace Echelon
