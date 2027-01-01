#include <doctest.h>

#include "TempDir.hpp"

#include "ECS/Components.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

using namespace Echelon;

namespace {
    /** Readable test IDs: Id(1) = 00000000-0000-4000-8000-000000000001. */
    std::string Id(int n) {
        std::string digits = std::to_string(n);
        return "00000000-0000-4000-8000-" + std::string(12 - digits.size(), '0') + digits;
    }

    /** One YAML entity; parent 0 = root. */
    std::string Node(int id, int parent, const std::vector<int>& children, const std::string& tag = "E") {
        std::string list;
        for (int c : children) list += (list.empty() ? "" : ", ") + Id(c);
        return "  - IDComponent: { ID: " + Id(id) + " }\n"
               "    TagComponent: { Tag: " + tag + " }\n"
               "    RelationshipComponent: { Parent: " + (parent ? Id(parent) : "~") + ", Children: [" + list + "] }\n";
    }

    Ref<Scene> Load(const TempDir& dir, const std::string& text) {
        auto scene = CreateRef<Scene>();
        REQUIRE(SceneSerializer(scene).Deserialize(dir.Write("s.ehscene", text)));
        return scene;
    }

    size_t Count(Scene& scene) { return scene.GetEntityRegistry().lock()->view<IDComponent>().size(); }

    RelationshipComponent Links(Scene& scene, int id) {
        Entity e = scene.FindEntityByUUID(UUID(Id(id)));
        REQUIRE(static_cast<bool>(e));
        return e.GetComponent<RelationshipComponent>();
    }

    bool HasLinks(Scene& scene, int id, int parent, const std::vector<int>& children) {
        const auto links = Links(scene, id);
        std::vector<UUID> expected;
        for (int c : children) expected.push_back(UUID(Id(c)));
        const bool parentOk = parent ? links.Parent == UUID(Id(parent)) : !links.Parent.has_value();
        return parentOk && links.Children == expected;
    }

    /** Every link has its counterpart, exactly once, and every parent chain ends. */
    void CheckConsistent(Scene& scene) {
        size_t children = 0, parented = 0;
        for (auto&& [e, id, links] : scene.GetEntityRegistry().lock()->view<IDComponent, RelationshipComponent>().each()) {
            children += links.Children.size();
            for (const UUID& c : links.Children) {
                Entity child = scene.FindEntityByUUID(c);
                REQUIRE(static_cast<bool>(child));
                CHECK((child.GetComponent<RelationshipComponent>().Parent == id.ID));
                CHECK(std::count(links.Children.begin(), links.Children.end(), c) == 1);
            }
            size_t steps = 0;
            for (auto parent = links.Parent; parent && steps <= Count(scene); ++steps) {
                Entity p = scene.FindEntityByUUID(*parent);
                REQUIRE(static_cast<bool>(p));
                parent = p.GetComponent<RelationshipComponent>().Parent;
            }
            CHECK(steps <= Count(scene));
            parented += links.Parent.has_value();
        }
        CHECK(children == parented);
    }

    std::string ReadText(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    }

    /** Entity IDs in the order the file lists them. */
    std::vector<std::string> FileOrder(const fs::path& file) {
        std::vector<std::string> ids;
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);)
            if (const auto at = line.find(" ID: "); at != std::string::npos)
                ids.push_back(line.substr(at + 5));
        return ids;
    }
}

// ---- What counts as a scene file ----

TEST_CASE("Scene data: a file that is not a scene fails to load and leaves the scene alone") {
    std::string text;
    SUBCASE("plain text")            { text = "hello"; }
    SUBCASE("empty file")            { text = ""; }
    SUBCASE("only a comment")        { text = "# nothing\n"; }
    SUBCASE("a list")                { text = "- Scene\n- Entities\n"; }
    SUBCASE("no Scene key")          { text = "Material:\n  Template: PBR.ehmaterialtype\n"; }
    SUBCASE("cut after Entities:")   { text = "Scene: X\nEntities:"; }
    SUBCASE("Entities is not a list"){ text = "Scene: X\nEntities: foo\n"; }

    TempDir dir;
    const auto file = dir.Write("s.ehscene", text);
    auto scene = CreateRef<Scene>("Keep");
    scene->AddEntity("Keep");
    bool ok = true;
    REQUIRE_NOTHROW(ok = SceneSerializer(scene).Deserialize(file));
    CHECK_FALSE(ok);
    CHECK(scene->GetName() == "Keep");
    CHECK(Count(*scene) == 1);
}

TEST_CASE("Scene data: loading a scene without entities clears the old ones") {
    TempDir dir;
    fs::path file;
    SUBCASE("no Entities key")         { file = dir.Write("s.ehscene", "Scene: Empty\n"); }
    SUBCASE("empty list")              { file = dir.Write("s.ehscene", "Scene: Empty\nEntities: []\n"); }
    SUBCASE("saved by the engine")     {
        file = dir.Path() / "s.ehscene";
        REQUIRE(SceneSerializer(CreateRef<Scene>("Empty")).Serialize(file));
    }
    auto scene = CreateRef<Scene>();
    scene->AddEntity("Stale");
    REQUIRE(SceneSerializer(scene).Deserialize(file));
    CHECK(scene->GetName() == "Empty");
    CHECK(Count(*scene) == 0);
}

// ---- Parent/child links ----

TEST_CASE("Scene data: valid links and child order are kept") {
    TempDir dir;
    auto scene = Load(dir, "Scene: X\nEntities:\n" +
        Node(1, 0, {4, 2, 3}) + Node(2, 1, {}) + Node(3, 1, {5}) + Node(4, 1, {}) + Node(5, 3, {}));
    CHECK(HasLinks(*scene, 1, 0, {4, 2, 3}));
    CHECK(HasLinks(*scene, 3, 1, {5}));
    CHECK(HasLinks(*scene, 5, 3, {}));
    CheckConsistent(*scene);
}

TEST_CASE("Scene data: broken links are repaired on load") {
    TempDir dir;
    std::string nodes;
    std::vector<int> ids;
    SUBCASE("root lists itself")          { nodes = Node(1, 0, {1}); ids = {1}; }
    SUBCASE("own parent")                 { nodes = Node(1, 1, {1}); ids = {1}; }
    SUBCASE("two roots list each other")  { nodes = Node(1, 0, {2}) + Node(2, 0, {1}); ids = {1, 2}; }
    SUBCASE("mutual lists, one parent")   { nodes = Node(1, 0, {2}) + Node(2, 1, {1}); ids = {1, 2}; }
    SUBCASE("parent loop with a tail")    {
        nodes = Node(4, 3, {}) + Node(1, 3, {2}) + Node(2, 1, {3}) + Node(3, 2, {1, 4});
        ids = {1, 2, 3, 4};
    }
    SUBCASE("child listed twice")         { nodes = Node(1, 0, {2, 2}) + Node(2, 1, {}); ids = {1, 2}; }
    SUBCASE("child listed by two parents"){ nodes = Node(1, 0, {3}) + Node(2, 0, {3}) + Node(3, 2, {}); ids = {1, 2, 3}; }
    SUBCASE("unknown IDs")                { nodes = Node(1, 9, {8, 2}) + Node(2, 1, {}); ids = {1, 2}; }
    SUBCASE("parent does not list it")    { nodes = Node(1, 0, {}) + Node(2, 1, {}); ids = {1, 2}; }

    auto scene = Load(dir, "Scene: X\nEntities:\n" + nodes);
    REQUIRE(Count(*scene) == ids.size());
    CheckConsistent(*scene);
    for (int id : ids)   // the audit's crash: deleting such an entity recursed forever
        if (Entity e = scene->FindEntityByUUID(UUID(Id(id))))
            scene->DestroyEntity(e);
    CHECK(Count(*scene) == 0);
}

TEST_CASE("Scene data: Parent decides, and unlisted children are added after the listed ones") {
    TempDir dir;
    auto scene = Load(dir, "Scene: X\nEntities:\n" +
        Node(1, 0, {4, 9, 5, 4}) + Node(2, 1, {}) + Node(3, 1, {}) + Node(4, 1, {}) + Node(5, 0, {}));
    CHECK(HasLinks(*scene, 1, 0, {4, 2, 3}));
    CHECK(HasLinks(*scene, 5, 0, {}));
}

TEST_CASE("Scene data: a duplicate ID gets a new one and the first entity keeps the links") {
    TempDir dir;
    auto scene = Load(dir, "Scene: X\nEntities:\n" +
        Node(1, 0, {2}) + Node(2, 1, {}, "First") + Node(2, 1, {3}, "Copy") + Node(3, 2, {}));
    REQUIRE(Count(*scene) == 4);
    CheckConsistent(*scene);
    CHECK(HasLinks(*scene, 2, 1, {3}));
    CHECK(scene->FindEntityByUUID(UUID(Id(2))).GetComponent<TagComponent>().Tag == "First");
    CHECK(Links(*scene, 1).Children.size() == 2);   // the copy is still a child of 1

    scene->DestroyEntity(scene->FindEntityByUUID(UUID(Id(2))));
    CHECK(Count(*scene) == 2);
}

TEST_CASE("Scene data: null and malformed IDs get a new one, and nothing links to them") {
    TempDir dir;
    auto scene = Load(dir,
        "Scene: X\nEntities:\n"
        "  - IDComponent: { ID: nonsense }\n"
        "  - IDComponent: { ID: 00000000-0000-0000-0000-000000000000 }\n"
        "  - IDComponent: { ID: ~ }\n"
        "  - IDComponent: {}\n"
        "  - TagComponent: { Tag: No ID }\n"
        "  - RelationshipComponent: { Parent: garbage, Children: [garbage] }\n");
    REQUIRE(Count(*scene) == 6);
    CheckConsistent(*scene);
    for (auto&& [e, id, links] : scene->GetEntityRegistry().lock()->view<IDComponent, RelationshipComponent>().each()) {
        CHECK_FALSE(id.ID.IsNull());
        CHECK((static_cast<entt::entity>(scene->FindEntityByUUID(id.ID)) == e));   // unique
        CHECK_FALSE(links.Parent.has_value());
    }
}

TEST_CASE("Scene data: a very deep hierarchy loads, stays bounded and can be deleted") {
    constexpr int count = 3000;
    std::string text = "Scene: Deep\nEntities:\n";
    for (int i = count; i >= 1; --i)   // deepest first
        text += Node(i, i - 1, i < count ? std::vector<int>{i + 1} : std::vector<int>{});
    TempDir dir;
    auto scene = Load(dir, text);
    REQUIRE(Count(*scene) == count);

    auto& registry = *scene->GetEntityRegistry().lock();
    size_t visited = 0;
    int deepest = 0;
    scene->GetSceneGraph().TraverseDFS(registry, [&](UUID, int depth) { ++visited; deepest = std::max(deepest, depth); });
    CHECK(visited == count);
    CHECK(deepest < 1024);

    const auto roots = scene->GetSceneGraph().GetRoots(registry);
    for (const UUID& root : roots)
        scene->DestroyEntity(scene->FindEntityByUUID(root));
    CHECK(Count(*scene) == 0);
}

TEST_CASE("Scene data: TraverseDFS visits parents first and children in order") {
    TempDir dir;
    auto scene = Load(dir, "Scene: X\nEntities:\n" +
        Node(1, 0, {4, 2}) + Node(2, 1, {}) + Node(3, 4, {}) + Node(4, 1, {3}));
    std::vector<std::pair<std::string, int>> seen;
    scene->GetSceneGraph().TraverseDFS(*scene->GetEntityRegistry().lock(),
                                       [&](UUID id, int depth) { seen.emplace_back(id.ToString(), depth); });
    CHECK((seen == std::vector<std::pair<std::string, int>>{{Id(1), 0}, {Id(4), 1}, {Id(3), 2}, {Id(2), 1}}));
}

// ---- Component values ----

TEST_CASE("Scene data: enum values outside the known range fall back to the default") {
    CHECK((LightComponent::Deserialize(YAML::Load("{ Type: 1 }")).Type == LightType::Point));
    CHECK((LightComponent::Deserialize(YAML::Load("{ Type: 2 }")).Type == LightType::Spot));
    for (const char* text : {"{ Type: 3 }", "{ Type: 1000 }", "{ Type: 4294967295 }", "{ Type: -1 }", "{ Type: foo }"}) {
        CAPTURE(text);
        CHECK((LightComponent::Deserialize(YAML::Load(text)).Type == LightType::Directional));
    }
    CHECK((CameraComponent::Deserialize(YAML::Load("{ ProjectionType: 7 }")).Cam.GetProjectionType()
           == ProjectionType::Perspective));
}

TEST_CASE("Scene data: both projections' settings survive a round trip") {
    ProjectionType type = ProjectionType::Perspective;
    SUBCASE("perspective active")  { type = ProjectionType::Perspective; }
    SUBCASE("orthographic active") { type = ProjectionType::Orthographic; }

    TempDir dir;
    const auto file = dir.Path() / "s.ehscene";
    auto scene = CreateRef<Scene>();
    Entity e = scene->AddEntity("Camera");
    const UUID id = e.GetComponent<IDComponent>().ID;
    auto& saved = e.AddComponent<CameraComponent>().Cam;
    saved.SetPerspective(75.0f, 0.25f, 500.0f);
    saved.SetOrthographic(20.0f, -5.0f, 50.0f);
    saved.SetProjectionType(type);
    const glm::mat4 projection = saved.GetProjectionMatrix();
    REQUIRE(SceneSerializer(scene).Serialize(file));

    auto loaded = CreateRef<Scene>();
    REQUIRE(SceneSerializer(loaded).Deserialize(file));
    const auto cam = loaded->FindEntityByUUID(id).GetComponent<CameraComponent>().Cam;
    CHECK((cam.GetProjectionType() == type));
    CHECK(cam.GetFOV() == 75.0f);
    CHECK(cam.GetNearClip() == 0.25f);
    CHECK(cam.GetFarClip() == 500.0f);
    CHECK(cam.GetOrthoSize() == 20.0f);
    CHECK(cam.GetOrthoNearClip() == -5.0f);
    CHECK(cam.GetOrthoFarClip() == 50.0f);
    CHECK((cam.GetProjectionMatrix() == projection));
}

// ---- Reparenting ----

TEST_CASE("Scene data: a reparent that would give non-finite values is refused") {
    Scene scene;
    Entity oldParent = scene.AddEntity("Old"), flat = scene.AddEntity("Flat"), child = scene.AddEntity("Child");
    REQUIRE(scene.SetParent(child, oldParent));
    auto& local = child.GetComponent<TransformComponent>();
    local.Position = {1, 2, 3};

    Entity target = flat;
    size_t flatChildren = 0;
    SUBCASE("parent scale is zero on one axis") { flat.GetComponent<TransformComponent>().Scale = {1, 0, 1}; }
    SUBCASE("grandparent scale is zero") {
        flat.GetComponent<TransformComponent>().Scale = glm::vec3(0.0f);
        target = scene.AddEntity("Inner");
        REQUIRE(scene.SetParent(target, flat));
        flatChildren = 1;
    }
    SUBCASE("detaching from an infinite parent") {
        oldParent.GetComponent<TransformComponent>().Position.x = std::numeric_limits<float>::infinity();
        target = Entity();
    }
    scene.ReparentKeepingWorldTransform(child, target);

    const auto& now = child.GetComponent<TransformComponent>();
    CHECK((now.Position == glm::vec3(1, 2, 3)));
    CHECK((now.Rotation == glm::vec3(0.0f)));
    CHECK((now.Scale == glm::vec3(1.0f)));
    const UUID childId = child.GetComponent<IDComponent>().ID;
    CHECK((child.GetComponent<RelationshipComponent>().Parent == oldParent.GetComponent<IDComponent>().ID));
    CHECK((oldParent.GetComponent<RelationshipComponent>().Children == std::vector<UUID>{childId}));
    CHECK(flat.GetComponent<RelationshipComponent>().Children.size() == flatChildren);
}

TEST_CASE("Scene data: small scales decompose and reparent without moving the entity") {
    glm::vec3 scale(1.0f);
    SUBCASE("uniform")     { scale = glm::vec3(0.001f); }
    SUBCASE("one axis")    { scale = {1.0f, 1e-8f, 1.0f}; }
    SUBCASE("non-uniform") { scale = {2.0f, 0.0001f, 0.0002f}; }
    SUBCASE("mirrored")    { scale = {-0.001f, 0.001f, 0.001f}; }

    Scene scene;
    Entity parent = scene.AddEntity("Parent"), e = scene.AddEntity("Small");
    parent.GetComponent<TransformComponent>() = TransformComponent({4, 5, 6}, {0, 90, 0}, glm::vec3(1.0f));
    e.GetComponent<TransformComponent>() = TransformComponent({1, 2, 3}, {10, 20, 30}, scale);
    const glm::mat4 before = scene.GetWorldTransform(e);

    const auto checkUnmoved = [&] {
        const glm::mat4 now = scene.GetWorldTransform(e);
        for (int c = 0; c < 4; ++c) {
            CAPTURE(c);
            CHECK(glm::length(now[c] - before[c]) <= 0.001f * glm::length(before[c]));   // relative: tiny columns count too
        }
    };
    glm::vec3 position, rotation, worldScale;
    REQUIRE(scene.GetWorldTRS(e, position, rotation, worldScale));
    CHECK(glm::length(position - glm::vec3(1, 2, 3)) < 0.001f);

    scene.ReparentKeepingWorldTransform(e, parent);
    CHECK(e.GetComponent<RelationshipComponent>().Parent.has_value());
    checkUnmoved();
    scene.ReparentKeepingWorldTransform(e, Entity());
    CHECK_FALSE(e.GetComponent<RelationshipComponent>().Parent.has_value());
    checkUnmoved();
}

TEST_CASE("Scene data: GetWorldTRS reports a transform it cannot decompose") {
    Scene scene;
    Entity e = scene.AddEntity("Flat");
    e.GetComponent<TransformComponent>() = TransformComponent({1, 2, 3}, {0, 0, 0}, {1, 0, 1});
    glm::vec3 position(7), rotation(7), scale(7);
    CHECK_FALSE(scene.GetWorldTRS(e, position, rotation, scale));
    CHECK((position == glm::vec3(7) && rotation == glm::vec3(7) && scale == glm::vec3(7)));   // outputs untouched
}

// ---- Entity order ----

TEST_CASE("Scene data: saving, loading and saving again gives the same file") {
    TempDir dir;
    const auto first = dir.Path() / "1.ehscene", second = dir.Path() / "2.ehscene";
    auto scene = CreateRef<Scene>("Order");
    for (const char* name : {"A", "B", "C", "D", "E"}) scene->AddEntity(name);
    scene->RemoveEntity("B");
    REQUIRE(SceneSerializer(scene).Serialize(first));

    auto loaded = CreateRef<Scene>();
    REQUIRE(SceneSerializer(loaded).Deserialize(first));
    REQUIRE(SceneSerializer(loaded).Serialize(second));
    std::vector<std::string> names;
    for (const YAML::Node& entity : YAML::LoadFile(first.string())["Entities"])
        names.push_back(entity["TagComponent"]["Tag"].as<std::string>());
    CHECK((names == std::vector<std::string>{"A", "C", "D", "E"}));
    CHECK(ReadText(first) == ReadText(second));
}

TEST_CASE("Scene data: DefaultProject's scene loads complete and keeps its order when saved") {
    const fs::path shipped = fs::path(ECHELON_REPO_DIR) / "DefaultProject/Scenes/Default.ehscene";
    auto scene = CreateRef<Scene>();
    REQUIRE(SceneSerializer(scene).Deserialize(shipped));
    CHECK(scene->GetName() == "Default Scene");
    CHECK(Count(*scene) == 13);
    CheckConsistent(*scene);

    TempDir dir;
    const auto saved = dir.Path() / "s.ehscene";
    REQUIRE(SceneSerializer(scene).Serialize(saved));
    REQUIRE(FileOrder(shipped).size() == 13);
    CHECK(FileOrder(saved) == FileOrder(shipped));
}
