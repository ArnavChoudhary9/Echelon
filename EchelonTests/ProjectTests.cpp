#include <doctest.h>

#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "ECS/Components.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"

#include <iterator>

using namespace Echelon;

namespace {
    /** Create / Load change the process-wide active project: put the old one back, even if a REQUIRE throws. */
    struct ActiveProjectGuard {
        Ref<Project> Previous = Project::GetActive();
        ~ActiveProjectGuard() { Project::SetActive(Previous); }
    };

    std::string ReadFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }

    const fs::path kPipeline = "Assets/Pipelines/Forward.ehpipeline";
}

TEST_CASE("Project: Create makes the folders, project file, default scene and basic pipeline") {
    TempDir dir;
    ActiveProjectGuard guard;
    const fs::path root = dir.Path() / "Game";

    auto project = Project::Create(root, "Game");
    REQUIRE(project);
    CHECK(Project::GetActive() == project);

    for (const char* folder : { "Scenes", "Assets", "Resources", "Builds" }) {
        CAPTURE(folder);
        CHECK(fs::is_directory(root / folder));
    }
    CHECK(project->GetProjectFilePath() == root / "Game.ehproj");
    CHECK(fs::is_regular_file(root / "Game.ehproj"));
    CHECK(project->GetConfig().StartScene == "Default.ehscene");
    CHECK(fs::is_regular_file(root / "Scenes/Default.ehscene"));
    CHECK(project->GetCurrentScene());
    CHECK(project->GetCurrentScenePath() == root / "Scenes/Default.ehscene");
    // Without a template the seeded pipeline is the shipped Basic preset.
    CHECK(ReadFile(root / kPipeline) == ReadFile(fs::path(ECHELON_REPO_DIR) / "Renderers/Ray/Templates/Pipelines/Basic.ehpipeline"));
}

TEST_CASE("Project: Create copies the given pipeline template") {
    TempDir dir;
    ActiveProjectGuard guard;
    const auto templ = dir.Write("Custom.ehpipeline", "RenderPipeline: { passes: [] } # custom\n");

    REQUIRE(Project::Create(dir.Path() / "Game", "Game", templ));
    CHECK(ReadFile(dir.Path() / "Game" / kPipeline) == ReadFile(templ));
}

TEST_CASE("Project: Create falls back to the basic pipeline when the template cannot be copied") {
    TempDir dir;
    ActiveProjectGuard guard;

    REQUIRE(Project::Create(dir.Path() / "Game", "Game", dir.Path() / "missing.ehpipeline"));
    CHECK(ReadFile(dir.Path() / "Game" / kPipeline).find("name: forward") != std::string::npos);
}

TEST_CASE("Project: Create never overwrites an existing pipeline or default scene") {
    TempDir dir;
    ActiveProjectGuard guard;
    const auto templ    = dir.Write("Custom.ehpipeline", "from the template");
    const auto pipeline = dir.Write((fs::path("Game") / kPipeline).string(), "my pipeline");
    const auto scene    = dir.Write("Game/Scenes/Default.ehscene", "Scene: Mine\nEntities: []\n");

    REQUIRE(Project::Create(dir.Path() / "Game", "Game", templ));
    CHECK(ReadFile(pipeline) == "my pipeline");
    REQUIRE(Project::Create(dir.Path() / "Game", "Game"));
    CHECK(ReadFile(pipeline) == "my pipeline");
    CHECK(ReadFile(scene) == "Scene: Mine\nEntities: []\n");
}

TEST_CASE("Project: Save and Load round trip") {
    TempDir dir;
    ActiveProjectGuard guard;
    auto created = Project::Create(dir.Path(), "My Game: 2");   // ':' needs YAML quoting
    REQUIRE(created);
    created->GetConfig().StartScene = "Levels/One.ehscene";
    REQUIRE(created->Save());
    fs::remove(dir.Path() / kPipeline);
    fs::remove_all(dir.Path() / "Builds");

    auto loaded = Project::Load(created->GetProjectFilePath());
    REQUIRE(loaded);
    CHECK(Project::GetActive() == loaded);
    CHECK(loaded->GetConfig().Name == "My Game: 2");
    CHECK(loaded->GetConfig().StartScene == "Levels/One.ehscene");
    CHECK(loaded->GetRootDirectory() == dir.Path());
    CHECK(loaded->GetScenesDirectory() == dir.Path() / "Scenes");
    CHECK(loaded->GetAssetsDirectory() == dir.Path() / "Assets");
    CHECK(fs::is_directory(dir.Path() / "Builds"));      // missing folders are recreated
    CHECK_FALSE(fs::exists(dir.Path() / kPipeline));     // deleting the pipeline is a supported opt-out
}

TEST_CASE("Project: the renderer is stored in the project file and only SetRenderer changes it") {
    TempDir dir;
    ActiveProjectGuard guard;
    REQUIRE(Project::Create(dir.Path(), "Game: 2", {}, "Ray"));   // a name that needs quoting
    const auto file     = dir.Path() / "Game: 2.ehproj";
    const auto original = ReadFile(file);

    auto project = Project::Load(file);
    REQUIRE(project);
    CHECK(project->GetConfig().Renderer == "Ray");
    REQUIRE(project->SetRenderer("Toon"));
    CHECK(Project::Load(file)->GetConfig().Renderer == "Toon");
    REQUIRE(project->SetRenderer("Ray"));
    CHECK(ReadFile(file) == original);

    // Unknown keys and an ignored start scene survive; opening writes nothing.
    const std::string old = "Project:\n  Name: Game\n  StartScene: ../outside.txt\n  Extra: 1";
    dir.Write("Game: 2.ehproj", old);
    project = Project::Load(file);
    REQUIRE(project);
    CHECK(project->GetConfig().Renderer.empty());
    CHECK(ReadFile(file) == old);
    REQUIRE(project->SetRenderer("Toon"));
    CHECK(ReadFile(file) == old + "\n  Renderer: Toon\nVersion: 1");

    for (const std::string broken : { "Project: [unclosed", "plain text", "Other: 1" }) {
        CAPTURE(broken);
        dir.Write("Game: 2.ehproj", broken);
        CHECK_FALSE(project->SetRenderer("Ray"));
        CHECK(ReadFile(file) == broken);
        CHECK(project->GetConfig().Renderer == "Toon");
    }
}

TEST_CASE("Project: Load of a missing or malformed file fails and keeps the active project") {
    TempDir dir;
    ActiveProjectGuard guard;
    auto active = CreateRef<Project>();
    Project::SetActive(active);

    fs::path file;
    SUBCASE("missing file")     { file = dir.Path() / "nope.ehproj"; }
    SUBCASE("empty file")       { file = dir.Write("p.ehproj", ""); }
    SUBCASE("YAML syntax error"){ file = dir.Write("p.ehproj", "Project: [unclosed"); }
    SUBCASE("no Project key")   { file = dir.Write("p.ehproj", "Other: { Name: X }\n"); }

    Ref<Project> loaded;
    REQUIRE_NOTHROW(loaded = Project::Load(file));
    CHECK_FALSE(loaded);
    CHECK(Project::GetActive() == active);
}

TEST_CASE("Project: NewScene, SaveSceneAs and OpenScene") {
    TempDir dir;
    ActiveProjectGuard guard;
    AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>());   // not Init(): no watcher
    auto project = Project::Create(dir.Path(), "Game");
    REQUIRE(project);

    auto scene = project->NewScene("Level");
    REQUIRE(scene);
    CHECK(project->GetCurrentScene() == scene);
    CHECK(scene->GetName() == "Level");
    CHECK(project->GetCurrentScenePath() == dir.Path() / "Scenes/Default.ehscene");   // the configured start scene
    const UUID id = scene->AddEntity("Player").GetComponent<IDComponent>().ID;

    const fs::path saved = dir.Path() / "Scenes/Levels/One.ehscene";
    REQUIRE(project->SaveSceneAs("Levels/One.ehscene"));   // creates the sub-folder
    CHECK(fs::is_regular_file(saved));
    CHECK(project->GetCurrentScenePath() == saved);

    fs::path request;
    SUBCASE("relative to Scenes")          { request = "Levels/One.ehscene"; }
    SUBCASE("legacy path with Scenes/")    { request = "Scenes/Levels/One.ehscene"; }
    SUBCASE("absolute")                    { request = saved; }

    project->NewScene("Other");
    auto opened = project->OpenScene(request);
    REQUIRE(opened);
    CHECK(opened != scene);
    CHECK(project->GetCurrentScene() == opened);
    CHECK(fs::equivalent(project->GetCurrentScenePath(), saved));
    CHECK(opened->GetName() == "Level");
    CHECK(static_cast<bool>(opened->FindEntityByUUID(id)));
}

TEST_CASE("Project: SaveScene writes the current scene, OpenScene re-reads the file") {
    TempDir dir;
    ActiveProjectGuard guard;
    AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>());
    auto project = Project::Create(dir.Path(), "Game");
    REQUIRE(project);
    REQUIRE(project->OpenScene("Default.ehscene"));

    const UUID id = project->GetCurrentScene()->AddEntity("Added").GetComponent<IDComponent>().ID;
    fs::remove_all(dir.Path() / "Scenes");   // removed while the editor runs: recreated on save
    REQUIRE(project->SaveScene());

    project->GetCurrentScene()->AddEntity("Unsaved");
    auto reopened = project->OpenScene("Default.ehscene");
    REQUIRE(reopened);
    CHECK(reopened->GetEntityRegistry().lock()->view<IDComponent>().size() == 1);
    CHECK(static_cast<bool>(reopened->FindEntityByUUID(id)));
}

TEST_CASE("Project: a failed OpenScene keeps the current scene") {
    TempDir dir;
    ActiveProjectGuard guard;
    AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>());
    auto project = Project::Create(dir.Path(), "Game");
    REQUIRE(project);
    dir.Write("Scenes/Broken.ehscene", "Entities: [unclosed");
    const auto scene = project->GetCurrentScene();
    const auto path  = project->GetCurrentScenePath();

    CHECK_FALSE(project->OpenScene("Missing.ehscene"));
    CHECK_FALSE(project->OpenScene("Broken.ehscene"));
    CHECK(project->GetCurrentScene() == scene);
    CHECK(project->GetCurrentScenePath() == path);
}

TEST_CASE("Project: saving without a scene fails") {
    Project project;
    CHECK_FALSE(project.SaveScene());
    CHECK_FALSE(project.SaveSceneAs("X.ehscene"));
}
