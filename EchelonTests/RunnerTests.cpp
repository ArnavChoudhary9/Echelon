#include <doctest.h>

#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "Asset/Importers/Script/ScriptImporter.hpp"
#include "ECS/Components.hpp"
#include "Logger/LogBuffer.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Script/ScriptRuntime.hpp"

#include <iterator>
#include <map>

using namespace Echelon;

namespace {
    /** @brief Every file and folder under @p root, with the files' contents. */
    std::map<std::string, std::string> Snapshot(const fs::path& root) {
        std::map<std::string, std::string> tree;
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            std::string text;
            if (entry.is_regular_file()) {
                std::ifstream in(entry.path(), std::ios::binary);
                text.assign(std::istreambuf_iterator<char>(in), {});
            }
            tree[entry.path().string()] = text;
        }
        return tree;
    }

    constexpr const char* kProject = "Version: 1\nProject:\n  Name: P\n  StartScene: Default.ehscene\n";
    constexpr const char* kScene   = "Version: 1\nScene: S\nEntities: []\n";

    /** What the runner does to a project before it plays it. */
    struct ReadOnly {
        Ref<Project>          Previous = Project::GetActive();
        AssetManager::LookOnly NoMeta;
        ReadOnly() {
            AssetManager::Get().Shutdown();
            AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>());
            AssetManager::Get().RegisterImporter(CreateRef<ScriptImporter>());
        }
        ~ReadOnly() { Project::SetActive(Previous); }
    };
}

TEST_CASE("runner: opening read only never creates, repairs or picks another project") {
    ReadOnly mode;
    TempDir dir;
    fs::create_directories(dir.Path() / "empty");
    dir.Write("broken/P.ehproj", "not a project");
    dir.Write("good/P.ehproj", kProject);
    const auto before = Snapshot(dir.Path());

    CHECK_FALSE(Project::Open(dir.Path() / "nothing", true));
    CHECK_FALSE(Project::Open(dir.Path() / "empty", true));
    CHECK_FALSE(Project::Open(dir.Path() / "broken", true));
    CHECK_FALSE(Project::Open(dir.Path() / "broken/P.ehproj", true));
    CHECK_FALSE(Project::Open(dir.Path() / "good/Typo.ehproj", true));   // not the one beside it
    CHECK(Project::Open(dir.Path() / "good", true));   // no Scenes, Assets, Resources or Builds yet
    CHECK(Snapshot(dir.Path()) == before);
}

TEST_CASE("runner: a missing, broken or outside start scene is refused and nothing changes") {
    ReadOnly mode;
    TempDir dir;
    std::string start = "Default.ehscene";
    SUBCASE("missing") {}
    SUBCASE("garbage") { dir.Write("P/Scenes/Default.ehscene", "garbage"); }
    SUBCASE("bad entity") {
        dir.Write("P/Scenes/Default.ehscene", "Scene: S\nEntities:\n  - TransformComponent: { Position: nonsense }\n");
    }
    SUBCASE("outside the project") {
        start = "../../Other.ehscene";
        dir.Write("Other.ehscene", kScene);
        fs::create_directories(dir.Path() / "P/Scenes");
    }
    dir.Write("P/P.ehproj", "Version: 1\nProject:\n  Name: P\n  StartScene: " + start + "\n");
    const auto before = Snapshot(dir.Path());

    const auto project = Project::Open(dir.Path() / "P", true);
    REQUIRE(project);
    CHECK_FALSE(project->OpenExistingStartScene());
    CHECK_FALSE(project->GetCurrentScene());
    CHECK(Snapshot(dir.Path()) == before);
}

TEST_CASE("runner: playing assets without a usable .meta writes none") {
    ReadOnly mode;
    TempDir dir;
    dir.Write("P/P.ehproj", kProject);
    dir.Write("P/Scenes/Default.ehscene", kScene);
    dir.Write("P/Assets/Scripts/New.as", "class New {}");
    dir.Write("P/Assets/Scripts/Old.as", "class Old {}");
    dir.Write("P/Assets/Scripts/Old.as.meta", "broken");
    dir.Write("P/Assets/Scripts/Copy.as", "class Copy {}");
    dir.Write("P/Assets/Scripts/Copy.as.meta", "Version: 1\nHandle: 12345678-1234-1234-1234-123456789abc\nType: Script\n");
    fs::copy_file(dir.Path() / "P/Assets/Scripts/Copy.as.meta", dir.Path() / "P/Assets/Scripts/New.as.meta");
    const auto before = Snapshot(dir.Path());

    const auto project = Project::Open(dir.Path() / "P", true);
    REQUIRE(project);
    REQUIRE(project->OpenExistingStartScene());
    for (const char* name : { "Scripts/New.as", "Scripts/Old.as", "Scripts/Copy.as" })
        CHECK_FALSE(AssetManager::Get().GetHandle(name).IsNull());
    CHECK(Snapshot(dir.Path()) == before);
}

TEST_CASE("runner: a failing script is logged once and switched off, and the run goes on") {
    TempDir dir;
    const Ref<Project> previous = Project::GetActive();
    AssetManager& assets = AssetManager::Get();
    assets.Shutdown();
    assets.RegisterImporter(CreateRef<ScriptImporter>());
    Project::Create(dir.Path() / "P", "P");
    dir.Write("P/Assets/Scripts/Bad.as", R"(class Bad {
        void OnUpdate(float) { entity.transform.position.x += 1; int zero = 0; int y = 1 / zero; }
        void OnDestroy() { entity.transform.position.y += 1; } })");
    dir.Write("P/Assets/Scripts/Ctor.as", "class Ctor { Ctor() { int zero = 0; int y = 1 / zero; } }");
    dir.Write("P/Assets/Scripts/Good.as", "class Good { void OnUpdate(float) { entity.transform.position.z += 1; } }");
    const Ref<Scene> scene = CreateRef<Scene>("S");
    Entity entity = scene->AddEntity("e");
    auto& component = entity.AddComponent<ScriptComponent>();
    for (const char* name : { "Scripts/Bad.as", "Scripts/Ctor.as", "Scripts/Good.as" })
        component.Scripts.push_back({ assets.GetHandle(name), name, {} });
    const uint64_t seen = LogBuffer::Get().LatestSeq();

    ScriptRuntime runtime;
    runtime.SetSwitchOffFailed(true);
    runtime.Start(scene);
    for (int i = 0; i < 3; ++i) runtime.Tick(SceneRuntime::kFixedStep);
    CHECK_FALSE(runtime.IsPaused());
    CHECK(entity.GetComponent<TransformComponent>().Position == glm::vec3(1, 0, 3));
    runtime.Stop();
    CHECK(entity.GetComponent<TransformComponent>().Position.y == 0.0f);   // no OnDestroy either

#ifndef ECHELON_DIST
    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(seen, entries);
    int bad = 0, ctor = 0;
    for (const LogEntry& entry : entries) {
        bad  += entry.Message.find("Bad.as:") != std::string::npos;
        ctor += entry.Message.find("Ctor.as:") != std::string::npos;
    }
    CHECK(bad == 1);
    CHECK(ctor == 1);
#endif
    Project::SetActive(previous);
}
