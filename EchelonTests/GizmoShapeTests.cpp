// The light and camera icons and shapes without their drawing (EchelonEditor/GizmoShapes.hpp).
#include <doctest.h>

#include "GizmoShapes.hpp"
#include "ECS/Entity.hpp"
#include "Scene/Scene.hpp"
#include "Renderer/RendererAPI.hpp"
#include "Scene/SceneRuntime.hpp"

#include <filesystem>
#include <limits>

using namespace Echelon;

namespace {
    const glm::vec2 kPos{ 10, 20 }, kSize{ 800, 600 };

    void Near(const glm::vec3& a, const glm::vec3& b, float eps = 0.001f) {
        for (int i = 0; i < 3; ++i) CHECK(std::abs(a[i] - b[i]) < eps);
    }

    Entity Child(Scene& scene, Entity parent, const TransformComponent& tc) {
        Entity e = scene.AddEntity("e");
        e.GetComponent<TransformComponent>() = tc;
        if (parent) scene.SetParent(e, parent);
        return e;
    }

    glm::vec3 DirectionOf(Scene& scene, Entity e) {
        return LightPoseOf(*scene.GetEntityRegistry().lock(), static_cast<entt::entity>(e)).Direction;
    }
}

TEST_CASE("Gizmo shapes: a light shines as the renderer has it, without roll or its own scale") {
    Scene scene("s");
    // Rolled and mirrored: neither changes where it shines.
    Entity plain = Child(scene, {}, { { 0, 0, 0 }, { -90, 0, 0 }, { 1, 1, 1 } });
    Entity rolled = Child(scene, {}, { { 0, 0, 0 }, { -90, 0, 70 }, { -2, 3, -1 } });
    Near(DirectionOf(scene, plain), { 0, -1, 0 });
    Near(DirectionOf(scene, rolled), { 0, -1, 0 });
    Near(DirectionOf(scene, Child(scene, {}, { { 0, 0, 0 }, { 0, 90, 0 }, { 1, 1, 1 } })), { -1, 0, 0 });

    // The parent's rotation and uneven scale turn it; the position is the world one.
    Entity parent = Child(scene, {}, { { 1, 2, 3 }, { 0, 90, 0 }, { 4, 1, 1 } });
    Entity child = Child(scene, parent, { { 0, 0, -2 }, { -45, 0, 0 }, { 1, 1, 1 } });
    Near(DirectionOf(scene, child), glm::normalize(glm::mat3(scene.GetWorldTransform(parent)) * glm::vec3(0, -1, -1)));
    Near(LightPoseOf(*scene.GetEntityRegistry().lock(), static_cast<entt::entity>(child)).Position, { -1, 2, 3 });

    // A parent that squashes the direction away leaves the local one.
    Entity flat = Child(scene, {}, { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } });
    Near(DirectionOf(scene, Child(scene, flat, { { 0, 0, 0 }, { 0, 0, 0 }, { 1, 1, 1 } })), { 0, 0, -1 });
}

TEST_CASE("Gizmo shapes: spot cones have the light's angles and reach its range, not further") {
    const glm::vec3 apex(1, 2, 3), dir(0, -1, 0);   // straight down: the fallback axis
    LightComponent light;
    light.Range = 8.0f; light.InnerAngle = 15.0f; light.OuterAngle = 40.0f;
    int outer = 0, inner = 0;
    for (const auto& [a, b] : SpotShape(apex, dir, light.Range, light.InnerAngle, light.OuterAngle))
        for (const glm::vec3& point : { a, b }) {
            if (glm::length(point - apex) < 1e-3f) continue;
            CHECK(glm::length(point - apex) == doctest::Approx(8.0f));
            const float cosine = glm::dot(glm::normalize(point - apex), dir);
            CHECK(cosine >= light.CosOuter() - 1e-4f);
            outer += cosine == doctest::Approx(light.CosOuter()).epsilon(1e-4);
            inner += cosine == doctest::Approx(light.CosInner()).epsilon(1e-4);
        }
    CHECK(outer > 40);
    CHECK(inner > 40);
    // An inner angle above the outer one cuts off at the outer one, as the shader does.
    for (const auto& [a, b] : SpotShape(apex, dir, 8.0f, 80.0f, 30.0f))
        for (const glm::vec3& point : { a, b })
            if (glm::length(point - apex) > 1e-3f)
                CHECK(glm::dot(glm::normalize(point - apex), dir) >= std::cos(glm::radians(30.0f)) - 1e-4f);
}

TEST_CASE("Gizmo shapes: values from a scene file draw what the light does") {
    const glm::vec3 apex(0.0f), dir(0, -1, 0);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    // A range below zero reaches nothing: no sphere, and no cone pointing backwards.
    for (const Segments& shape : { PointShape(apex, -5.0f), SpotShape(apex, dir, -5.0f, 10.0f, 20.0f) })
        for (const auto& [a, b] : shape) CHECK(glm::length(b) < 1e-5f);
    // The shader compares cosines, so these angles light what 30 degrees does.
    for (const float angle : { -30.0f, 330.0f, 390.0f })
        for (const auto& [a, b] : SpotShape(apex, dir, 1.0f, angle, angle))
            for (const glm::vec3& point : { a, b })
                if (glm::length(point) > 1e-3f)
                    CHECK(glm::dot(glm::normalize(point), dir) >= std::cos(glm::radians(30.0f)) - 1e-4f);
    // NaN angles draw nothing.
    const glm::mat4 view = glm::ortho(-4.0f, 4.0f, -3.0f, 3.0f, -10.0f, 10.0f);
    for (const auto& [from, to] : SpotShape(apex, dir, 1.0f, nan, nan))
        CHECK_FALSE(ProjectSegment(view, from, to, kPos, kSize));
}

TEST_CASE("Gizmo shapes: point circles are the range; sun rays run along the light") {
    const Segments point = PointShape({ 1, 0, 0 }, 5.0f);
    CHECK(point.size() == 144);
    for (const auto& [a, b] : point) CHECK(glm::length(a - glm::vec3(1, 0, 0)) == doctest::Approx(5.0f));
    const glm::vec3 dir = glm::normalize(glm::vec3(1, -2, 0));
    int rays = 0;
    for (const auto& [a, b] : SunShape({ 0, 0, 0 }, dir, 2.0f))
        rays += glm::length(b - a - dir * 2.0f) < 1e-4f;
    CHECK(rays == 5);
}

TEST_CASE("Gizmo shapes: the camera shape is what Play looks through") {
    for (const ProjectionType type : { ProjectionType::Perspective, ProjectionType::Orthographic }) {
        Scene scene("s");
        Entity parent = Child(scene, {}, { { 3, 1, 0 }, { 0, 35, 0 }, { 2, 2, 2 } });
        Entity camera = Child(scene, parent, { { 0, 2, 4 }, { -20, 10, 15 }, { 1, 1, 1 } });
        auto& component = camera.AddComponent<CameraComponent>();
        component.Cam.SetProjectionType(type);
        const auto registry = scene.GetEntityRegistry().lock();

        // Placed before Play has ever set the camera up, at a new viewport size.
        const Camera placed = PlacedCamera(*registry, static_cast<entt::entity>(camera), 400, 400);
        CHECK(placed.GetAspectRatio() == doctest::Approx(1.0f));
        const Segments shape = CameraShape(placed);
        CHECK(shape.size() == (type == ProjectionType::Perspective ? 16 : 12));

        SetSceneViewportSize(scene, 400, 400);
        RenderView view;
        REQUIRE(GetPrimaryCameraView(scene, view));
        for (size_t i = 0; i < 12; ++i)
            for (const glm::vec3& corner : { shape[i].first, shape[i].second }) {
                const glm::vec4 clip = view.Projection * view.View * glm::vec4(corner, 1.0f);
                for (int axis = 0; axis < 3; ++axis) CHECK(std::abs(clip[axis] / clip.w) == doctest::Approx(1.0f).epsilon(0.01));
            }

        component.FixedAspect = true;
        CHECK(PlacedCamera(*registry, static_cast<entt::entity>(camera), 100, 400).GetAspectRatio() == doctest::Approx(1.0f));
    }
}

TEST_CASE("Gizmo shapes: projection and clipping at the near plane") {
    const glm::mat4 perspective = glm::perspective(glm::radians(90.0f), 4.0f / 3.0f, 1.0f, 100.0f);
    const glm::mat4 ortho = glm::ortho(-4.0f, 4.0f, -3.0f, 3.0f, 1.0f, 100.0f);
    for (const glm::mat4& vp : { perspective, ortho }) {
        const auto middle = ProjectPoint(vp, { 0, 0, -10 }, kPos, kSize);
        REQUIRE(middle);
        CHECK(middle->x == doctest::Approx(410));
        CHECK(middle->y == doctest::Approx(320));
        CHECK(ProjectPoint(vp, { 0, 1, -10 }, kPos, kSize)->y < 320);   // up is up
        CHECK_FALSE(ProjectPoint(vp, { 0, 0, -0.5f }, kPos, kSize));   // between the eye and the near plane
        CHECK_FALSE(ProjectPoint(vp, { 0, 0, 10 }, kPos, kSize));

        CHECK_FALSE(ProjectSegment(vp, { 0, 0, 5 }, { 1, 0, 0 }, kPos, kSize));
        // One end behind: cut at the near plane, whichever end it is.
        const glm::vec3 front(1, 0, -10), behind(1, 0, 10);
        const auto cut = *ProjectPoint(vp, { 1, 0, -1.0001f }, kPos, kSize);
        const auto one = ProjectSegment(vp, front, behind, kPos, kSize);
        const auto other = ProjectSegment(vp, behind, front, kPos, kSize);
        REQUIRE(one);
        REQUIRE(other);
        CHECK(one->second.x == doctest::Approx(cut.x).epsilon(0.01));
        CHECK(other->first.x == doctest::Approx(cut.x).epsilon(0.01));
        CHECK(one->first.x == doctest::Approx(ProjectPoint(vp, front, kPos, kSize)->x));
    }
}

TEST_CASE("Gizmo shapes: of the icons under the mouse, the one nearest the camera is clicked") {
    const entt::entity nearOne{ 1 }, farOne{ 2 }, aside{ 3 };
    std::vector<SceneIcon> icons{ { nearOne, { 100, 100 }, 2.0f }, { farOne, { 105, 100 }, 9.0f }, { aside, { 300, 100 }, 1.0f } };
    SortIcons(icons);
    CHECK(IconAt(icons, { 102, 100 }, 28) == nearOne);
    CHECK(IconAt(icons, { 118, 100 }, 28) == farOne);
    CHECK(IconAt(icons, { 200, 100 }, 28) == entt::entity(entt::null));
    CHECK(IconAt(icons, { -3.4e38f, -3.4e38f }, 28) == entt::entity(entt::null));   // no mouse
}

TEST_CASE("Gizmo shapes: each viewport icon is in the repository") {
    for (const char* name : { "viewport_sun", "viewport_point", "viewport_spot", "viewport_camera" })
        for (const char* extension : { ".png", ".svg" }) {
            const std::string file = std::string(ECHELON_REPO_DIR "/EchelonEditor/Resources/Icons/Flat/") + name + extension;
            CAPTURE(file);
            CHECK(std::filesystem::exists(file));
        }
}
