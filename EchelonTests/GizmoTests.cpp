// The viewport handles' logic (EchelonEditor/GizmoLogic.hpp).
#include <doctest.h>

#include "GizmoLogic.hpp"
#include "TempDir.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <fstream>

using namespace Echelon;

namespace {
    glm::mat3 RotationOf(const glm::vec3& degrees) { return glm::mat3_cast(glm::quat(glm::radians(degrees))); }

    void CheckSame(const glm::mat3& a, const glm::mat3& b) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) CHECK(a[i][j] == doctest::Approx(b[i][j]).epsilon(0.001));
    }

    void CheckSame(const glm::vec3& a, const glm::vec3& b) {
        for (int i = 0; i < 3; ++i) CHECK(a[i] == doctest::Approx(b[i]).epsilon(0.001));
    }

    // A rotated, unevenly scaled parent and a child with a mirrored axis.
    const TransformComponent kParent({ 3, -2, 5 }, { 20, 40, -15 }, { 2, 0.5f, 3 });
    const TransformComponent kChild({ 1, 2, 3 }, { 10, -20, 30 }, { -1.5f, 2, 0.5f });
}

TEST_CASE("Gizmo: moving under a rotated, scaled parent writes the position only") {
    const glm::mat4 parent = ComposeLocalTransform(kParent);
    const glm::mat4 start  = parent * ComposeLocalTransform(kChild);
    glm::mat4 world = start;
    world[3] += glm::vec4(4, 0, -1, 0);
    TransformComponent tc = kChild;
    ApplyHandle(GizmoMode::Move, parent, world, kChild, start, tc);
    CheckSame(glm::vec3((parent * ComposeLocalTransform(tc))[3]), glm::vec3(world[3]));
    CHECK(tc.Rotation == kChild.Rotation);
    CHECK(tc.Scale == kChild.Scale);
}

TEST_CASE("Gizmo: scaling multiplies the scale of the dragged axis, keeping its sign") {
    const glm::mat4 parent = ComposeLocalTransform(kParent);
    const glm::mat4 start  = parent * ComposeLocalTransform(kChild);
    glm::mat4 world = start;
    world[0] *= 3.0f;
    TransformComponent tc = kChild;
    ApplyHandle(GizmoMode::Scale, parent, world, kChild, start, tc);
    CheckSame(tc.Scale, { -4.5f, 2.0f, 0.5f });
    CHECK(tc.Position == kChild.Position);
    CHECK(tc.Rotation == kChild.Rotation);
}

TEST_CASE("Gizmo: rotating under a rotated parent writes the rotation only") {
    TransformComponent parentTc = kParent;
    parentTc.Scale = { 2, 2, 2 };   // uneven scale would shear, which no transform can hold
    const glm::mat4 parent = ComposeLocalTransform(parentTc);
    const glm::mat4 start  = parent * ComposeLocalTransform(kChild);
    // 30 degrees about the world's Y, at the entity's own origin, as the handle does it.
    glm::mat4 world = glm::rotate(glm::mat4(1.0f), glm::radians(30.0f), { 0, 1, 0 }) * start;
    world[3] = start[3];
    TransformComponent tc = kChild;
    ApplyHandle(GizmoMode::Rotate, parent, world, kChild, start, tc);
    CheckSame(glm::mat3(parent * ComposeLocalTransform(tc)), glm::mat3(world));
    CHECK(tc.Position == kChild.Position);
    CHECK(tc.Scale == kChild.Scale);
}

TEST_CASE("Gizmo: rotating under an unevenly scaled parent still gives a rotation") {
    const glm::mat4 parent = ComposeLocalTransform(kParent);
    const glm::mat4 start  = parent * ComposeLocalTransform(kChild);
    TransformComponent tc = kChild;
    ApplyHandle(GizmoMode::Rotate, parent, start, kChild, start, tc);   // no change: the same rotation back
    CheckSame(RotationOf(tc.Rotation), RotationOf(kChild.Rotation));
}

TEST_CASE("Gizmo: many small turns through 90 degrees of pitch do not jump") {
    const glm::mat4 parent = ComposeLocalTransform(kParent);   // uneven, so every step is squared up
    for (const glm::vec3& scale : { glm::vec3(1, 2, 3), kChild.Scale }) {
        for (const glm::vec3& axis : { glm::vec3(0, 1, 0), glm::vec3(1, 0, 0), glm::vec3(1, 1, 1) }) {
            TransformComponent tc(kChild.Position, { 30, 0, 50 }, scale);
            for (int step = 0; step < 144; ++step) {
                const TransformComponent start = tc;
                const glm::mat4 before = parent * ComposeLocalTransform(tc);
                glm::mat4 world = glm::rotate(glm::mat4(1.0f), glm::radians(5.0f), glm::normalize(axis)) * before;
                world[3] = before[3];
                ApplyHandle(GizmoMode::Rotate, parent, world, start, before, tc);
                CHECK(tc.Position == kChild.Position);
                CHECK(tc.Scale == scale);
                // The turn itself is small. A shearing parent magnifies it, but never to a flip.
                const glm::quat a(glm::radians(start.Rotation)), b(glm::radians(tc.Rotation));
                CHECK(std::abs(glm::dot(a, b)) > std::cos(glm::radians(45.0f)));
                for (int i = 0; i < 3; ++i) CHECK(std::abs(tc.Rotation[i] - start.Rotation[i]) <= 180.0f);
            }
        }
    }
}

TEST_CASE("Gizmo: Euler angles stay nearest the last ones") {
    // The same rotation in other numbers is not swapped for the textbook ones.
    for (const glm::vec3& angles : { glm::vec3(0, 170, 0), glm::vec3(10, 100, -20), glm::vec3(350, 0, 725),
                                     glm::vec3(-200, -95, 185) }) {
        const glm::vec3 back = EulerNear(RotationOf(angles), angles);
        CheckSame(back, angles);
    }
    // Turning about Y past 90 degrees keeps counting up.
    glm::vec3 last(0.0f);
    for (int step = 1; step <= 48; ++step) {
        last = EulerNear(RotationOf({ 0.0f, step * 7.5f, 0.0f }), last);
        CHECK(last.y == doctest::Approx(step * 7.5f).epsilon(0.001));
        CHECK(std::abs(last.x) < 0.01f);
        CHECK(std::abs(last.z) < 0.01f);
    }
    // Straight up and down, where x and z turn about the same axis.
    for (const float y : { 90.0f, -90.0f, 89.999f }) {
        const glm::vec3 angles(25.0f, y, 40.0f);
        CheckSame(RotationOf(EulerNear(RotationOf(angles), angles)), RotationOf(angles));
        CheckSame(RotationOf(EulerNear(RotationOf(angles), glm::vec3(0.0f))), RotationOf(angles));
    }
}

TEST_CASE("Gizmo: no handles where a drag could not be written back") {
    CHECK(CanHaveHandles(ComposeLocalTransform(kParent), kChild));
    CHECK_FALSE(CanHaveHandles(glm::scale(glm::mat4(1.0f), { 1, 0, 1 }), kChild));
    CHECK(CanHaveHandles(glm::scale(glm::mat4(1.0f), glm::vec3(1e-4f)), kChild));
    CHECK_FALSE(CanHaveHandles(glm::mat4(1.0f), TransformComponent({ 0, 0, 0 }, { 0, 0, 0 }, { 1, 1, 0 })));
}

TEST_CASE("Gizmo: the camera and its parents carry the view") {
    entt::registry reg;
    const auto make = [&reg](std::optional<UUID> parent) {
        const entt::entity e = reg.create();
        const UUID id;
        reg.emplace<IDComponent>(e, id);
        reg.emplace<TransformComponent>(e);
        reg.emplace<RelationshipComponent>(e).Parent = parent;
        return std::pair(e, id);
    };
    const auto [rig, rigId]   = make(std::nullopt);
    const auto [eye, eyeId]   = make(rigId);
    const auto [child, _]     = make(eyeId);
    CHECK(PrimaryCamera(reg) == entt::entity(entt::null));
    reg.emplace<CameraComponent>(eye).Primary = true;
    CHECK(PrimaryCamera(reg) == eye);
    CHECK(Carries(reg, eye, eye));
    CHECK(Carries(reg, rig, eye));
    CHECK_FALSE(Carries(reg, child, eye));
    CHECK_FALSE(Carries(reg, rig, entt::null));
}

TEST_CASE("Gizmo: through an orthographic camera the mouse ray starts in front of the entity") {
    const glm::mat4 view = glm::lookAt(glm::vec3(30, 25, 40), glm::vec3(0), glm::vec3(0, 1, 0));
    const auto depthOf = [](const glm::mat4& v, const glm::vec3& p) { return -(v * glm::vec4(p, 1)).z; };
    // ImGuizmo's ray runs from clip depth 0 to 1, starting at the one nearer the eye.
    const auto rayEnd = [](const glm::mat4& v, const glm::mat4& p, float depth) {
        const glm::vec4 h = glm::inverse(p * v) * glm::vec4(0.3f, -0.4f, depth, 1.0f);
        return glm::vec3(h) / h.w;
    };
    const glm::mat4 ortho = glm::ortho(-8.0f, 8.0f, -5.0f, 5.0f, -200.0f, 1000.0f);   // middle depth 400
    // Behind the eye, just in front, either side of the middle, near the far plane.
    for (const float depth : { -199.0f, 0.5f, 399.0f, 401.0f, 999.0f }) {
        CAPTURE(depth);
        const glm::vec3 at = glm::vec3(glm::inverse(view) * glm::vec4(3, -2, -depth, 1));
        glm::mat4 v = view, p = ortho;
        HandleCamera(v, p, at);
        const glm::vec4 was = ortho * view * glm::vec4(at, 1), is = p * v * glm::vec4(at, 1);
        CHECK(is.x == doctest::Approx(was.x).epsilon(0.001));
        CHECK(is.y == doctest::Approx(was.y).epsilon(0.001));
        CHECK(is.w == was.w);
        CHECK(p[2][3] < 0.0f);   // or ImGuizmo draws the far half of the rotation rings
        CHECK(depthOf(v, rayEnd(v, p, 0)) < depthOf(v, at));
        CHECK(depthOf(v, rayEnd(v, p, 1)) > depthOf(v, at));
        CHECK(std::abs(depthOf(v, rayEnd(v, p, 0))) < std::abs(depthOf(v, rayEnd(v, p, 1))));
    }
    // The fault: untouched, the ray starts beyond a near entity.
    CHECK(depthOf(view, rayEnd(view, ortho, 0)) > 100.0f);

    const glm::mat4 perspective = glm::perspective(1.0f, 1.6f, 0.1f, 100.0f);
    glm::mat4 v = view, p = perspective;
    HandleCamera(v, p, { 1, 2, 3 });
    CHECK(v == view);
    CHECK(p == perspective);
}

TEST_CASE("Gizmo: an axis pointing into the screen is masked") {
    const glm::mat4 ortho = glm::ortho(-8.0f, 8.0f, -5.0f, 5.0f, -1.0f, 1000.0f);
    const glm::mat4 perspective = glm::perspective(1.0f, 1.6f, 0.1f, 100.0f);
    const auto look = [](const glm::vec3& eye, const glm::vec3& up = { 0, 1, 0 }) {
        return glm::lookAt(eye, glm::vec3(0), up);
    };
    const glm::mat4 at = glm::translate(glm::mat4(1.0f), { 2, 1, 0 });
    const auto is = [](const glm::bvec3& got, bool x, bool y, bool z) { return got == glm::bvec3(x, y, z); };

    CHECK(is(AxesIntoScreen(look({ 0, 0, 10 }), ortho, at, false), false, false, true));    // front
    CHECK(is(AxesIntoScreen(look({ 10, 0, 0 }), ortho, at, false), true, false, false));    // side
    CHECK(is(AxesIntoScreen(look({ 0, 10, 0 }, { 0, 0, -1 }), ortho, at, false), false, true, false));   // top
    CHECK(is(AxesIntoScreen(look({ 0.002f, 0, 10 }), ortho, at, false), false, false, true));   // 0.01 degrees off
    CHECK(is(AxesIntoScreen(look({ 10, 8, 10 }), ortho, at, false), false, false, false));

    // Local axes follow the entity: turned a quarter about Y, its X points into a front view.
    const glm::mat4 turned = glm::rotate(at, glm::radians(90.0f), { 0, 1, 0 });
    CHECK(is(AxesIntoScreen(look({ 0, 0, 10 }), ortho, turned, true), true, false, false));
    CHECK(is(AxesIntoScreen(look({ 0, 0, 10 }), ortho, turned, false), false, false, true));

    // Perspective goes by the line to the entity, not the way the camera faces.
    CHECK(is(AxesIntoScreen(look({ 0, 0, 10 }), perspective, glm::mat4(1.0f), false), false, false, true));
    CHECK(is(AxesIntoScreen(look({ 0, 0, 10 }), perspective, glm::translate(glm::mat4(1.0f), { 4, 0, 0 }), false),
             false, false, false));
}

TEST_CASE("Gizmo: settings are remembered, and bad steps are not taken") {
    const TempDir dir;
    const auto file = dir.Path() / "gizmo.yaml";
    GizmoSettings saved;
    saved.Local = saved.Snap = true;
    saved.Icons = false;
    saved.MoveStep = 2.0f;
    saved.RotateStep = 45.0f;
    saved.ScaleStep = 0.25f;
    saved.Save(file);
    GizmoSettings read;
    read.Load(file);
    CHECK(read.Local);
    CHECK(read.Snap);
    CHECK_FALSE(read.Icons);
    CHECK(read.MoveStep == 2.0f);
    CHECK(read.RotateStep == 45.0f);
    CHECK(read.ScaleStep == 0.25f);

    std::ofstream(file) << "MoveStep: -1\nRotateStep: .nan\nScaleStep: lots\n";
    GizmoSettings bad;
    bad.Load(file);
    CHECK(bad.MoveStep == 0.5f);
    CHECK(bad.RotateStep == 15.0f);
    CHECK(bad.ScaleStep == 0.1f);

    for (const char* text : { "", "7", "[1, 2]", "MoveStep: [", "MoveStep: 0\nRotateStep: .inf\n" }) {
        std::ofstream(file) << text;
        GizmoSettings broken;
        broken.Load(file);
        CHECK(broken.MoveStep == 0.5f);
        CHECK(broken.RotateStep == 15.0f);
        CHECK_FALSE(broken.Snap);
        CHECK(broken.Icons);
    }
}
