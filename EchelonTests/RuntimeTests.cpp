#include <doctest.h>

#include "ECS/Components.hpp"
#include "Renderer/RendererAPI.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneRuntime.hpp"

#include <vector>

using namespace Echelon;

namespace {
    struct Recorder : SceneRuntime {
        std::vector<float> Updates;
        int Fixed = 0;
        void Update(float dt) override { Updates.push_back(dt); }
        void FixedUpdate() override { ++Fixed; }
        void Reset() { Updates.clear(); Fixed = 0; }
    };

    constexpr float kFrame = SceneRuntime::kFixedStep;
}

TEST_CASE("Runtime: one update a tick, fixed updates at 60 Hz") {
    Recorder runtime;
    runtime.Tick(1.0f);   // not started
    CHECK(runtime.Updates.empty());
    CHECK(runtime.Fixed == 0);

    runtime.Start(CreateRef<Scene>("S"));
    runtime.Tick(1.0f / 120.0f);
    CHECK(runtime.Updates.size() == 1);
    CHECK(runtime.Fixed == 0);
    runtime.Tick(1.0f / 120.0f);
    CHECK(runtime.Updates.size() == 2);
    CHECK(runtime.Fixed == 1);
    runtime.Tick(1.0f / 30.0f);
    CHECK(runtime.Updates.back() == doctest::Approx(1.0f / 30.0f));
    CHECK(runtime.Fixed == 3);
}

TEST_CASE("Runtime: a long frame runs at most 5 fixed steps, keeps no backlog and caps dt") {
    Recorder runtime;
    runtime.Start(CreateRef<Scene>("S"));
    runtime.Tick(1.0f);
    CHECK(runtime.Fixed == 5);
    CHECK(runtime.Updates == std::vector<float>{ SceneRuntime::kMaxDelta });

    runtime.Reset();
    runtime.Tick(0.0f);
    CHECK(runtime.Fixed == 0);
}

TEST_CASE("Runtime: pause runs nothing, step runs one of each, resume forgets the partial step") {
    Recorder runtime;
    runtime.Start(CreateRef<Scene>("S"));
    runtime.Step();          // ignored: not paused
    runtime.Tick(0.01f);     // part of a fixed step
    runtime.Reset();

    runtime.SetPaused(true);
    CHECK(runtime.IsPaused());
    runtime.Tick(1.0f);
    CHECK(runtime.Updates.empty());
    CHECK(runtime.Fixed == 0);

    runtime.Step();
    CHECK(runtime.Updates.empty());   // runs at the next tick
    runtime.Tick(1.0f);
    runtime.Tick(1.0f);
    CHECK(runtime.Updates == std::vector<float>{ kFrame });
    CHECK(runtime.Fixed == 1);

    runtime.Reset();
    runtime.Step();
    runtime.SetPaused(false);   // drops the pending step
    runtime.Tick(0.01f);
    CHECK(runtime.Updates.size() == 1);
    CHECK(runtime.Fixed == 0);
}

TEST_CASE("Runtime: stop releases the scene, and start clears pause and leftover time") {
    Recorder runtime;
    auto scene = CreateRef<Scene>("S");
    const WeakRef<Scene> held = scene;
    runtime.Start(scene);
    scene = nullptr;
    CHECK(runtime.IsRunning());
    runtime.Tick(0.01f);
    runtime.SetPaused(true);

    runtime.Stop();
    runtime.Stop();
    CHECK_FALSE(runtime.IsRunning());
    CHECK(held.expired());

    runtime.Start(CreateRef<Scene>("T"));
    CHECK_FALSE(runtime.IsPaused());
    runtime.Reset();
    runtime.Tick(0.01f);
    CHECK(runtime.Fixed == 0);
}

TEST_CASE("Runtime: the Primary camera's view is taken in world space") {
    auto scene = CreateRef<Scene>("S");
    RenderView view;
    view.ClearColor = glm::vec4(0.5f);
    CHECK_FALSE(GetPrimaryCameraView(*scene, view));

    Entity pivot = scene->AddEntity("Pivot"), camera = scene->AddEntity("Camera");
    pivot.GetComponent<TransformComponent>().Position  = { 1.0f, 2.0f, 3.0f };
    camera.GetComponent<TransformComponent>().Position = { 0.0f, 0.0f, 4.0f };
    REQUIRE(scene->SetParent(camera, pivot));
    camera.AddComponent<CameraComponent>().Primary = true;

    REQUIRE(GetPrimaryCameraView(*scene, view));
    const glm::vec3 eye = glm::vec3(glm::inverse(view.View)[3]);
    CHECK(eye.x == doctest::Approx(1.0f));
    CHECK(eye.y == doctest::Approx(2.0f));
    CHECK(eye.z == doctest::Approx(7.0f));
    CHECK(view.Projection == camera.GetComponent<CameraComponent>().Cam.GetProjectionMatrix());
    CHECK(view.ClearColor == glm::vec4(0.5f));

    // No finite world transform: the camera's own is used.
    pivot.GetComponent<TransformComponent>().Scale = glm::vec3(0.0f);
    REQUIRE(GetPrimaryCameraView(*scene, view));
    CHECK(glm::vec3(glm::inverse(view.View)[3]).z == doctest::Approx(4.0f));

    camera.GetComponent<CameraComponent>().Primary = false;
    CHECK_FALSE(GetPrimaryCameraView(*scene, view));
}

TEST_CASE("Scene: a copy has the same entities and components, and changing it leaves the source alone") {
    CHECK(Scene::Copy(nullptr) == nullptr);

    auto source = CreateRef<Scene>("Source");
    Entity parent = source->AddEntity("Parent"), child = source->AddEntity("Child");
    REQUIRE(source->SetParent(child, parent));
    child.GetComponent<TransformComponent>().Position = { 1.0f, 2.0f, 3.0f };
    child.AddComponent<MeshComponent>().MeshSource = "a.obj";
    child.AddComponent<MaterialComponent>().MaterialSource = "a.ehmaterial";
    child.AddComponent<CameraComponent>().Primary = false;
    child.AddComponent<LightComponent>().Intensity = 3.5f;
    const UUID childId = child.GetComponent<IDComponent>().ID;

    auto copy = Scene::Copy(source);
    CHECK(copy->GetName() == "Source");
    Entity twin = copy->FindEntityByUUID(childId);
    REQUIRE(twin);
    CHECK(twin.GetComponent<TagComponent>().Tag == "Child");
    CHECK(twin.GetComponent<TransformComponent>().Position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(twin.GetComponent<RelationshipComponent>().Parent == parent.GetComponent<IDComponent>().ID);
    CHECK(twin.GetComponent<MeshComponent>().MeshSource == "a.obj");
    CHECK(twin.GetComponent<MaterialComponent>().MaterialSource == "a.ehmaterial");
    CHECK_FALSE(twin.GetComponent<CameraComponent>().Primary);
    CHECK(twin.GetComponent<LightComponent>().Intensity == 3.5f);

    // Same order, so saving a copy writes the same file.
    auto ids = [](const Ref<Scene>& scene) {
        std::vector<UUID> out;
        auto registry = scene->GetEntityRegistry().lock();
        for (auto e : registry->view<IDComponent>()) out.push_back(registry->get<IDComponent>(e).ID);
        return out;
    };
    CHECK(ids(copy) == ids(source));

    twin.GetComponent<TransformComponent>().Position = glm::vec3(9.0f);
    CHECK(child.GetComponent<TransformComponent>().Position == glm::vec3(1.0f, 2.0f, 3.0f));
}
