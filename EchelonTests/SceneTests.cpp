#include <doctest.h>

#include "TempDir.hpp"

#include "ECS/Components.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"
#include "Scene/TransformUtils.hpp"

#include <algorithm>

using namespace Echelon;

namespace {
    UUID IdOf(Entity e) { return e.GetComponent<IDComponent>().ID; }
    bool Alive(Scene& scene, const UUID& id) { return static_cast<bool>(scene.FindEntityByUUID(id)); }
    size_t Count(Scene& scene) { return scene.GetEntityRegistry().lock()->view<IDComponent>().size(); }

    void CheckVec(const glm::vec3& actual, const glm::vec3& expected) {
        for (int i = 0; i < 3; ++i) {
            CAPTURE(i);
            CHECK(actual[i] == doctest::Approx(expected[i]).epsilon(0.001));
        }
    }

    void CheckMat(const glm::mat4& actual, const glm::mat4& expected) {
        for (int c = 0; c < 4; ++c) CheckVec(glm::vec3(actual[c]), glm::vec3(expected[c]));
    }

    void SetTransform(Entity e, glm::vec3 position, glm::vec3 rotation = glm::vec3(0.0f), float scale = 1.0f) {
        e.GetComponent<TransformComponent>() = TransformComponent(position, rotation, glm::vec3(scale));
    }

    glm::vec3 WorldPosition(Scene& scene, Entity e) { return glm::vec3(scene.GetWorldTransform(e)[3]); }

    /** root > child > grandchild */
    struct Family {
        Scene  S{"Family"};
        Entity Root = S.AddEntity("Root"), Child = S.AddEntity("Child"), Grandchild = S.AddEntity("Grandchild");
        UUID   RootId = IdOf(Root), ChildId = IdOf(Child), GrandchildId = IdOf(Grandchild);
        Family() {
            REQUIRE(S.SetParent(Child, Root));
            REQUIRE(S.SetParent(Grandchild, Child));
        }
    };
}

// ---- Serialization ----

TEST_CASE("Scene: a saved scene loads back with the same entities and components") {
    TempDir dir;
    const fs::path file = dir.Path() / "Test.ehscene";
    const UUID meshHandle, materialHandle;
    UUID parentId, childA, childB, orthoId;

    {
        auto scene = CreateRef<Scene>("My Scene: 1");
        Entity parent = scene->AddEntity("Parent \"quoted\"");
        Entity a = scene->AddEntity("A"), b = scene->AddEntity("B"), ortho = scene->AddEntity("Ortho");
        parentId = IdOf(parent); childA = IdOf(a); childB = IdOf(b); orthoId = IdOf(ortho);
        REQUIRE(scene->SetParent(a, parent));
        REQUIRE(scene->SetParent(b, parent));

        parent.GetComponent<TransformComponent>() = TransformComponent({1.5f, -2, 3}, {10, 20.25f, -30}, {1, 2, 0.5f});

        auto& mesh = a.AddComponent<MeshComponent>();
        mesh.MeshHandle = meshHandle;
        mesh.MeshSource = "Models/a.obj";
        auto& material = a.AddComponent<MaterialComponent>();
        material.MaterialHandle = materialHandle;
        material.MaterialSource = "Materials/a.ehmaterial";

        auto& camera = b.AddComponent<CameraComponent>();
        camera.Primary = false;
        camera.FixedAspect = true;
        camera.Cam.SetPerspective(75.0f, 0.25f, 500.0f);
        auto& light = b.AddComponent<LightComponent>();
        light.Type = LightType::Spot;
        light.Color = {0.25f, 0.5f, 0.75f};
        light.Intensity = 3.5f;
        light.Range = 42.0f;
        light.InnerAngle = 12.0f;
        light.OuterAngle = 18.0f;
        light.CastsShadows = false;
        light.ShadowBias = 0.01f;
        light.Enabled = false;

        ortho.AddComponent<CameraComponent>().Cam.SetOrthographic(20.0f, -5.0f, 50.0f);
        REQUIRE(SceneSerializer(scene).Serialize(file));
    }

    auto scene = CreateRef<Scene>();
    scene->AddEntity("Stale");   // loading replaces what was there
    REQUIRE(SceneSerializer(scene).Deserialize(file));
    CHECK(scene->GetName() == "My Scene: 1");
    REQUIRE(Count(*scene) == 4);

    Entity parent = scene->FindEntityByUUID(parentId), a = scene->FindEntityByUUID(childA);
    Entity b = scene->FindEntityByUUID(childB), ortho = scene->FindEntityByUUID(orthoId);
    REQUIRE(static_cast<bool>(parent));
    REQUIRE(static_cast<bool>(a));
    REQUIRE(static_cast<bool>(b));
    REQUIRE(static_cast<bool>(ortho));

    CHECK(parent.GetComponent<TagComponent>().Tag == "Parent \"quoted\"");
    CHECK(a.GetComponent<TagComponent>().Tag == "A");
    const auto& transform = parent.GetComponent<TransformComponent>();
    CheckVec(transform.Position, {1.5f, -2, 3});
    CheckVec(transform.Rotation, {10, 20.25f, -30});
    CheckVec(transform.Scale, {1, 2, 0.5f});

    const auto& links = parent.GetComponent<RelationshipComponent>();
    CHECK_FALSE(links.Parent.has_value());
    CHECK((links.Children == std::vector<UUID>{childA, childB}));   // order is kept
    CHECK((a.GetComponent<RelationshipComponent>().Parent == parentId));
    CHECK((b.GetComponent<RelationshipComponent>().Parent == parentId));

    REQUIRE(a.HasComponent<MeshComponent>());
    CHECK((a.GetComponent<MeshComponent>().MeshHandle == meshHandle));
    CHECK(a.GetComponent<MeshComponent>().MeshSource == "Models/a.obj");
    REQUIRE(a.HasComponent<MaterialComponent>());
    CHECK((a.GetComponent<MaterialComponent>().MaterialHandle == materialHandle));
    CHECK(a.GetComponent<MaterialComponent>().MaterialSource == "Materials/a.ehmaterial");
    CHECK_FALSE(b.HasComponent<MeshComponent>());

    REQUIRE(b.HasComponent<CameraComponent>());
    const auto& camera = b.GetComponent<CameraComponent>();
    CHECK_FALSE(camera.Primary);
    CHECK(camera.FixedAspect);
    CHECK((camera.Cam.GetProjectionType() == ProjectionType::Perspective));
    CHECK(camera.Cam.GetFOV() == doctest::Approx(75.0f));
    CHECK(camera.Cam.GetNearClip() == doctest::Approx(0.25f));
    CHECK(camera.Cam.GetFarClip() == doctest::Approx(500.0f));

    REQUIRE(ortho.HasComponent<CameraComponent>());
    const auto& orthoCamera = ortho.GetComponent<CameraComponent>();
    CHECK(orthoCamera.Primary);
    CHECK((orthoCamera.Cam.GetProjectionType() == ProjectionType::Orthographic));
    CHECK(orthoCamera.Cam.GetOrthoSize() == doctest::Approx(20.0f));
    CHECK(orthoCamera.Cam.GetOrthoNearClip() == doctest::Approx(-5.0f));
    CHECK(orthoCamera.Cam.GetOrthoFarClip() == doctest::Approx(50.0f));

    REQUIRE(b.HasComponent<LightComponent>());
    const auto& light = b.GetComponent<LightComponent>();
    CHECK((light.Type == LightType::Spot));
    CheckVec(light.Color, {0.25f, 0.5f, 0.75f});
    CHECK(light.Intensity == doctest::Approx(3.5f));
    CHECK(light.Range == doctest::Approx(42.0f));
    CHECK(light.InnerAngle == doctest::Approx(12.0f));
    CHECK(light.OuterAngle == doctest::Approx(18.0f));
    CHECK_FALSE(light.CastsShadows);
    CHECK(light.ShadowBias == doctest::Approx(0.01f));
    CHECK_FALSE(light.Enabled);
}

TEST_CASE("Scene: an empty scene round trips") {
    TempDir dir;
    const fs::path file = dir.Path() / "Empty.ehscene";
    REQUIRE(SceneSerializer(CreateRef<Scene>("Empty")).Serialize(file));

    auto scene = CreateRef<Scene>();
    REQUIRE(SceneSerializer(scene).Deserialize(file));
    CHECK(scene->GetName() == "Empty");
    CHECK(Count(*scene) == 0);
    CHECK(scene->GetSceneGraph().GetRoots(*scene->GetEntityRegistry().lock()).empty());
}

TEST_CASE("Scene: a missing or unparsable file fails and leaves the scene alone") {
    TempDir dir;
    fs::path file;
    SUBCASE("missing file")      { file = dir.Path() / "nope.ehscene"; }
    SUBCASE("YAML syntax error") { file = dir.Write("s.ehscene", "Scene: X\nEntities: [unclosed"); }

    auto scene = CreateRef<Scene>("Keep");
    const UUID id = IdOf(scene->AddEntity("Keep"));
    bool ok = true;
    REQUIRE_NOTHROW(ok = SceneSerializer(scene).Deserialize(file));
    CHECK_FALSE(ok);
    CHECK(scene->GetName() == "Keep");
    CHECK(Alive(*scene, id));
}

TEST_CASE("Scene: a malformed entity fails the load and leaves no half-loaded scene") {
    TempDir dir;
    const auto file = dir.Write("s.ehscene",
        "Scene: X\n"
        "Entities:\n"
        "  - TagComponent: { Tag: Good }\n"
        "  - TagComponent: { Tag: Bad }\n"
        "    TransformComponent: { Position: [1, two, 3], Rotation: [0, 0, 0], Scale: [1, 1, 1] }\n");

    auto scene = CreateRef<Scene>();
    bool ok = true;
    REQUIRE_NOTHROW(ok = SceneSerializer(scene).Deserialize(file));
    CHECK_FALSE(ok);
    CHECK(Count(*scene) == 0);
}

TEST_CASE("Scene: Serialize to an unwritable path fails") {
    TempDir dir;
    CHECK_FALSE(SceneSerializer(CreateRef<Scene>()).Serialize(dir.Path() / "no-such-folder/s.ehscene"));
}

// ---- Transforms and hierarchy ----

TEST_CASE("Scene: world transform is parentWorld * local over three levels") {
    Family f;
    SetTransform(f.Root,       {10, 0, 0}, {0, 90, 0}, 2.0f);
    SetTransform(f.Child,      {1, 0, 0},  {0, 0, 0},  3.0f);
    SetTransform(f.Grandchild, {0, 0, 1});

    // Rotating +90 degrees about Y takes +X to -Z and +Z to +X.
    CheckVec(WorldPosition(f.S, f.Root),       {10, 0, 0});
    CheckVec(WorldPosition(f.S, f.Child),      {10, 0, -2});   // 1 * 2 along -Z
    CheckVec(WorldPosition(f.S, f.Grandchild), {16, 0, -2});   // 1 * 3 * 2 along +X from the child
    CHECK(glm::length(glm::vec3(f.S.GetWorldTransform(f.Grandchild)[0])) == doctest::Approx(6.0f));

    glm::vec3 position, rotation, scale;
    REQUIRE(f.S.GetWorldTRS(f.Grandchild, position, rotation, scale));
    CheckVec(position, {16, 0, -2});
    CheckVec(scale, {6, 6, 6});
}

TEST_CASE("Scene: an invalid entity has an identity world transform") {
    Scene scene;
    CheckMat(scene.GetWorldTransform(Entity()), glm::mat4(1.0f));
    glm::vec3 position(7), rotation(7), scale(7);
    CHECK_FALSE(scene.GetWorldTRS(Entity(), position, rotation, scale));
    CheckVec(position, glm::vec3(7));   // outputs untouched
}

TEST_CASE("Scene: DecomposeToTransform inverts ComposeLocalTransform") {
    const TransformComponent in({1, -2, 3}, {20, 30, -40}, {1, 2, 0.5f});
    TransformComponent out;
    DecomposeToTransform(ComposeLocalTransform(in), out);
    CheckVec(out.Position, in.Position);
    CheckVec(out.Rotation, in.Rotation);
    CheckVec(out.Scale, in.Scale);
}

TEST_CASE("Scene: SetParent moves the child between parents and keeps its local transform") {
    Scene scene;
    Entity a = scene.AddEntity("A"), b = scene.AddEntity("B"), child = scene.AddEntity("Child");
    SetTransform(b, {5, 0, 0});
    SetTransform(child, {1, 2, 3});
    REQUIRE(scene.SetParent(child, a));
    REQUIRE(scene.SetParent(child, b));

    CHECK(a.GetComponent<RelationshipComponent>().Children.empty());
    CHECK((b.GetComponent<RelationshipComponent>().Children == std::vector<UUID>{IdOf(child)}));
    CHECK((child.GetComponent<RelationshipComponent>().Parent == IdOf(b)));
    CheckVec(child.GetComponent<TransformComponent>().Position, {1, 2, 3});
    CheckVec(WorldPosition(scene, child), {6, 2, 3});

    auto& registry = *scene.GetEntityRegistry().lock();
    CHECK(scene.GetSceneGraph().GetRoots(registry).size() == 2);
    CHECK((scene.GetSceneGraph().GetParent(IdOf(child), registry) == IdOf(b)));

    scene.DetachFromParent(child);
    CHECK_FALSE(child.GetComponent<RelationshipComponent>().Parent.has_value());
    CHECK(b.GetComponent<RelationshipComponent>().Children.empty());
    CHECK(scene.GetSceneGraph().GetRoots(registry).size() == 3);
}

TEST_CASE("Scene: ReparentKeepingWorldTransform does not move the entity") {
    Family f;
    SetTransform(f.Root,       {10, 0, 0}, {0, 45, 0},  2.0f);
    SetTransform(f.Child,      {1, 2, 3},  {30, 0, 0});
    SetTransform(f.Grandchild, {0, 1, 0},  {0, 0, 20});
    Entity other = f.S.AddEntity("Other");
    SetTransform(other, {-4, 1, 0}, {0, 0, 60}, 0.5f);
    const glm::mat4 before = f.S.GetWorldTransform(f.Grandchild);

    f.S.ReparentKeepingWorldTransform(f.Grandchild, other);
    CHECK((f.Grandchild.GetComponent<RelationshipComponent>().Parent == IdOf(other)));
    CheckMat(f.S.GetWorldTransform(f.Grandchild), before);

    f.S.ReparentKeepingWorldTransform(f.Grandchild, Entity());   // invalid parent: detach to root
    CHECK_FALSE(f.Grandchild.GetComponent<RelationshipComponent>().Parent.has_value());
    CheckMat(f.S.GetWorldTransform(f.Grandchild), before);
}

TEST_CASE("Scene: parenting that would form a cycle is refused and changes nothing") {
    Family f;
    SetTransform(f.Root, {1, 2, 3});
    CHECK_FALSE(f.S.SetParent(f.Root, f.Root));
    CHECK_FALSE(f.S.SetParent(f.Root, f.Grandchild));
    f.S.ReparentKeepingWorldTransform(f.Root, f.Grandchild);

    CHECK_FALSE(f.Root.GetComponent<RelationshipComponent>().Parent.has_value());
    CHECK(f.Grandchild.GetComponent<RelationshipComponent>().Children.empty());
    CheckVec(f.Root.GetComponent<TransformComponent>().Position, {1, 2, 3});
}

TEST_CASE("Scene: DestroyEntity removes the whole subtree by default") {
    Family f;
    f.S.DestroyEntity(f.Child);
    CHECK(Alive(f.S, f.RootId));
    CHECK_FALSE(Alive(f.S, f.ChildId));
    CHECK_FALSE(Alive(f.S, f.GrandchildId));
    CHECK(f.Root.GetComponent<RelationshipComponent>().Children.empty());   // no dangling link
}

TEST_CASE("Scene: removing a parent without its children promotes them to root") {
    Family f;
    SUBCASE("DestroyEntity(entity, false)") { f.S.DestroyEntity(f.Child, false); }
    SUBCASE("RemoveEntity(entity)")         { f.S.RemoveEntity(f.Child); }
    SUBCASE("RemoveEntity(name)")           { f.S.RemoveEntity("Child"); }

    CHECK_FALSE(Alive(f.S, f.ChildId));
    CHECK(f.Root.GetComponent<RelationshipComponent>().Children.empty());
    REQUIRE(Alive(f.S, f.GrandchildId));
    CHECK_FALSE(f.Grandchild.GetComponent<RelationshipComponent>().Parent.has_value());

    const auto& roots = f.S.GetSceneGraph().GetRoots(*f.S.GetEntityRegistry().lock());
    CHECK(roots.size() == 2);
    CHECK(std::find(roots.begin(), roots.end(), f.GrandchildId) != roots.end());
}
