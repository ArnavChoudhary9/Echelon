#include <doctest.h>

#include "TempDir.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/AssetMetadata.hpp"
#include "Asset/Importers/Material/MaterialImporter.hpp"
#include "Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"
#include "Core/FileUtils.hpp"
#include "ECS/Components.hpp"
#include "Logger/Sink.hpp"
#include "Project/Project.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"

#include <functional>
#include <iterator>

#ifdef ECHELON_PLATFORM_LINUX
    #include <csignal>
    #include <sys/resource.h>
    #include <unistd.h>
#endif

using namespace Echelon;

namespace {
    /** Create / Load change the process-wide active project: put the old one back. */
    struct Fixture {
        TempDir      Dir;
        Ref<Project> Previous = Project::GetActive();
        fs::path     Root     = Dir.Path() / "Game";

        Fixture()  { AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>()); }   // not Init(): no watcher
        ~Fixture() { Project::SetActive(Previous); }

        fs::path Write(const std::string& name, const std::string& text) const { return Dir.Write("Game/" + name, text); }

        Ref<Project> LoadWithStart(const std::string& startScene) const {
            return Project::Load(Write("Game.ehproj", "Project:\n  Name: Game\n  StartScene: \"" + startScene + "\"\n"));
        }
    };

    std::string ReadFile(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }

    int CountFiles(const fs::path& dir) {
        return static_cast<int>(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}));
    }

    const std::string kBroken =
        "Scene: Mine\nEntities:\n"
        "  - IDComponent: { ID: 6ba7b810-9dad-11d1-80b4-00c04fd430c8 }\n"
        "    TransformComponent: { Position: [1, 2], Rotation: [0, 0, 0], Scale: [1, 1, 1] }\n";
    const std::string kValid = "Scene: Mine\nEntities: []\n";
}

// ---------------------------------------------------------------- 1: start scene

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a broken start scene is backed up before a save can replace it") {
    const auto scene = Write("Scenes/Main.ehscene", kBroken);
    const auto older = Write("Scenes/Main.ehscene.bak", "older backup");
    const fs::path backup = Root / "Scenes/Main.ehscene.bak1";

    for (int launch = 0; launch < 2; ++launch) {
        auto project = LoadWithStart("Main.ehscene");
        REQUIRE(project);
        REQUIRE(project->OpenStartScene());
        CHECK(project->GetCurrentScenePath() == scene);
        CHECK(ReadFile(scene) == kBroken);    // untouched until the user saves
        CHECK(ReadFile(backup) == kBroken);
    }
    CHECK_FALSE(fs::exists(Root / "Scenes/Main.ehscene.bak2"));   // the second launch reused the copy

    REQUIRE(Project::GetActive());
    auto project = LoadWithStart("Main.ehscene");
    project->OpenStartScene();
    REQUIRE(project->SaveScene());
    CHECK(ReadFile(scene) != kBroken);
    CHECK(ReadFile(backup) == kBroken);
    CHECK(ReadFile(older) == "older backup");
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a start scene that can't be backed up is never the save target") {
    fs::create_directories(Root / "Scenes/Main.ehscene");   // a folder: neither loads nor copies
    auto project = LoadWithStart("Main.ehscene");
    REQUIRE(project);
    REQUIRE(project->OpenStartScene());
    CHECK(project->GetCurrentScenePath() == Root / "Scenes/Default1.ehscene");
    CHECK(project->SaveScene());
    CHECK(fs::is_directory(Root / "Scenes/Main.ehscene"));
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: without a start scene an existing Default.ehscene is opened, not replaced") {
    Write("Scenes/Default.ehscene", kValid);
    auto project = LoadWithStart("");
    REQUIRE(project);
    auto scene = project->OpenStartScene();
    REQUIRE(scene);
    CHECK(scene->GetName() == "Mine");
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a missing start scene is replaced in memory only") {
    std::string start;
    SUBCASE("plain")                 { start = "Levels/One.ehscene"; }
    SUBCASE("legacy Scenes/ prefix") { start = "Scenes/Levels/One.ehscene"; }
    auto project = LoadWithStart(start);
    REQUIRE(project);
    REQUIRE(project->OpenStartScene());
    const fs::path expected = Root / "Scenes/Levels/One.ehscene";
    CHECK(project->GetCurrentScenePath() == expected);
    CHECK_FALSE(fs::exists(expected));
    CHECK(project->SaveScene());
    CHECK(fs::is_regular_file(expected));
}

// ---------------------------------------------------------------- 2: start scene outside the project

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a start scene outside the project is refused") {
    const auto outside = Dir.Write("Game-other/precious.txt", "precious");
    fs::create_directories(Root / "Scenes");
    std::string start;
    SUBCASE("absolute")       { start = outside.string(); }
    SUBCASE("..")             { start = "../../Game-other/precious.txt"; }
    SUBCASE("symlink to another kind of file") { start = "link.ehscene"; fs::create_symlink(outside, Root / "Scenes/link.ehscene"); }
    SUBCASE("symlink folder") { start = "dir/precious.txt"; fs::create_directory_symlink(outside.parent_path(), Root / "Scenes/dir"); }
    SUBCASE("dangling symlink") {
        start = "link.ehscene";
        fs::create_symlink(outside.parent_path() / "new.txt", Root / "Scenes/link.ehscene");
    }
    SUBCASE("dangling symlink, legacy prefix") {
        start = "Scenes/link.ehscene";
        fs::create_symlink(outside.parent_path() / "new.txt", Root / "Scenes/link.ehscene");
    }
    SUBCASE("Default.ehscene is the link") {
        start = "";
        fs::create_symlink(outside, Root / "Scenes/Default.ehscene");
    }

    auto project = LoadWithStart(start);
    REQUIRE(project);
    CHECK(project->GetConfig().StartScene.empty());
    REQUIRE(project->OpenStartScene());
    REQUIRE(project->SaveScene());
    CHECK(ReadFile(outside) == "precious");
    CHECK(CountFiles(outside.parent_path()) == 1);   // no .meta, no .bak, no new file
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a scene outside the project is refused unless a link leads to it") {
    const auto outside = Dir.Write("x.ehscene", kValid);
    fs::create_directories(Root / "Scenes");
    std::string start;
    SUBCASE("absolute") { start = outside.string(); }
    SUBCASE("..")       { start = "../../x.ehscene"; }
    auto project = LoadWithStart(start);
    REQUIRE(project);
    CHECK(project->GetConfig().StartScene.empty());
    CHECK_FALSE(project->OpenScene(start));
    REQUIRE(project->OpenStartScene());
    REQUIRE(project->SaveScene());
    CHECK(ReadFile(outside) == kValid);
    CHECK_FALSE(fs::exists(outside.string() + ".meta"));
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a scene reached through a link out of the project loads and saves") {
    const auto shared = Dir.Write("Shared/Main.ehscene", kValid);
    fs::create_directories(Root);
    SUBCASE("linked Scenes folder") { fs::create_directory_symlink(shared.parent_path(), Root / "Scenes"); }
    SUBCASE("linked file") {
        fs::create_directories(Root / "Scenes");
        fs::create_symlink(shared, Root / "Scenes/Main.ehscene");
    }
    auto project = LoadWithStart("Main.ehscene");
    REQUIRE(project);
    auto scene = project->OpenStartScene();
    REQUIRE(scene);
    CHECK(scene->GetName() == "Mine");
    CHECK(project->GetCurrentScenePath() == Root / "Scenes/Main.ehscene");
    scene->AddEntity("Added");
    CHECK_FALSE(fs::exists(shared.string() + ".meta"));   // opening wrote nothing outside
    CHECK_FALSE(project->SaveScene());                    // not before the real file is confirmed
    CHECK(ReadFile(shared) == kValid);
    REQUIRE(project->UnconfirmedTarget(project->GetCurrentScenePath()) == fs::canonical(shared));
    project->ConfirmOutsideSave(fs::canonical(shared));
    REQUIRE(project->SaveScene());
    CHECK(ReadFile(shared).find("Added") != std::string::npos);
    CHECK_FALSE(fs::exists(shared.string() + ".bak"));

    // A copy made together with its .meta must not take over the handle, or reopening Main loads the copy.
    AssetMetadata meta;   // as an older version left it
    meta.Handle = AssetManager::Get().GetHandle(fs::canonical(shared).string());
    meta.Type   = AssetType::Scene;
    SaveMeta(meta, shared.string() + ".meta");
    fs::copy_file(shared, shared.parent_path() / "Copy.ehscene");
    fs::copy_file(shared.string() + ".meta", shared.parent_path() / "Copy.ehscene.meta");
    std::ofstream(shared.parent_path() / "Copy.ehscene") << "Scene: Copy\nEntities: []\n";
    if (!fs::exists(Root / "Scenes/Copy.ehscene"))
        fs::create_symlink(shared.parent_path() / "Copy.ehscene", Root / "Scenes/Copy.ehscene");
    auto copy = project->OpenScene("Copy.ehscene");
    REQUIRE(copy);
    CHECK(copy->GetName() == "Copy");
    auto again = project->OpenScene("Main.ehscene");
    REQUIRE(again);
    CHECK(again->GetName() == "Mine");
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a start scene inside the project works, absolute or through a link") {
    const auto scene = Write("Levels/One.ehscene", kValid);
    fs::create_directories(Root / "Scenes");
    std::string start;
    SUBCASE("absolute")         { start = scene.string(); }
    SUBCASE("root relative")    { start = "Levels/One.ehscene"; }
    SUBCASE("symlink")          { start = "link.ehscene"; fs::create_symlink(scene, Root / "Scenes/link.ehscene"); }
    SUBCASE("project opened through a link") {
        start = scene.string();
        fs::create_directory_symlink(Root, Dir.Path() / "Alias");
        LoadWithStart(start);
        auto project = Project::Load(Dir.Path() / "Alias/Game.ehproj");
        REQUIRE(project);
        CHECK(project->GetConfig().StartScene == start);
    }
    auto project = LoadWithStart(start);
    REQUIRE(project);
    auto opened = project->OpenStartScene();
    REQUIRE(opened);
    CHECK(opened->GetName() == "Mine");
}

// ---------------------------------------------------------------- 3: saves

TEST_CASE_FIXTURE(Fixture, "SaveSafety: WriteFileAtomic replaces the text and leaves nothing behind") {
    const auto file = Write("a.txt", "old");
    REQUIRE(WriteFileAtomic(file, "new"));
    CHECK(ReadFile(file) == "new");
    REQUIRE(WriteFileAtomic(Root / "b.txt", "created"));
    CHECK(ReadFile(Root / "b.txt") == "created");
    CHECK(CountFiles(Root) == 2);
    CHECK_FALSE(WriteFileAtomic(Root / "missing/c.txt", "x"));
}

#ifndef ECHELON_PLATFORM_WINDOWS
TEST_CASE_FIXTURE(Fixture, "SaveSafety: WriteFileAtomic keeps permissions and refuses a read-only file") {
    const auto file = Write("a.txt", "old");
    fs::permissions(file, fs::perms(0600));
    REQUIRE(WriteFileAtomic(file, "new"));
    CHECK(fs::status(file).permissions() == fs::perms(0600));

    fs::permissions(file, fs::perms(0444));
    CHECK_FALSE(WriteFileAtomic(file, "newer"));
    CHECK(ReadFile(file) == "new");
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: WriteFileAtomic writes through links but not through a planted temporary file") {
    const auto real = Write("real/a.txt", "old");
    fs::create_symlink("real/a.txt", Root / "link");
    fs::create_symlink("link", Root / "link2");
    REQUIRE(WriteFileAtomic(Root / "link2", "new"));
    CHECK(ReadFile(real) == "new");
    CHECK(fs::is_symlink(Root / "link"));
    CHECK(fs::is_symlink(Root / "link2"));

    const auto victim = Write("victim", "precious");
    fs::create_symlink(victim, real.string() + kTempFileExtension);
    REQUIRE(WriteFileAtomic(real, "newer"));
    CHECK(ReadFile(real) == "newer");
    CHECK(ReadFile(victim) == "precious");
}
#endif

#ifdef ECHELON_PLATFORM_LINUX
TEST_CASE_FIXTURE(Fixture, "SaveSafety: a write that fails half way reports it and keeps the old file") {
    auto project = Project::Create(Root, "Game");
    REQUIRE(project);
    fs::path file;
    std::function<bool()> save;
    SUBCASE("scene")    { file = project->GetCurrentScenePath(); save = [&] { return project->SaveScene(); }; }
    SUBCASE("project")  { file = project->GetProjectFilePath();  save = [&] { return project->Save(); }; }
    SUBCASE("meta")     { file = Write("a.meta", "old");       save = [&] { return SaveMeta({}, file); }; }
    SUBCASE("material") { file = Write("a.ehmaterial", "old"); save = [&] { return SaveMaterial(CreateRef<Material>(), file); }; }
    SUBCASE("template") {
        file = Write("a.ehmaterialtype", "old");
        save = [&] { return SaveMaterialTemplate(CreateRef<MaterialTemplate>(), file); };
    }
    const std::string before = ReadFile(file);
    const int files = CountFiles(file.parent_path());

    // Writes past 4 bytes fail, like on a full disk.
    rlimit old{};
    REQUIRE(getrlimit(RLIMIT_FSIZE, &old) == 0);
    const auto oldHandler = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit tiny{ 4, old.rlim_max };
    REQUIRE(setrlimit(RLIMIT_FSIZE, &tiny) == 0);
    const bool saved = save();
    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, oldHandler);

    CHECK_FALSE(saved);
    CHECK(ReadFile(file) == before);
    CHECK(CountFiles(file.parent_path()) == files);
    CHECK(save());
}
#endif

// ---------------------------------------------------------------- 4, 13, 19: loading and recovery

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a malformed project file fails to load and is kept by recovery") {
    std::string text, name;
    SUBCASE("plain text")         { text = "hello";              name = "Game.ehproj"; }
    SUBCASE("Project is a value") { text = "Project: foo\n";     name = "Game.ehproj"; }
    SUBCASE("syntax error")       { text = "Project: [unclosed"; name = "Game.ehproj"; }
    SUBCASE("other file name")    { text = "hello";              name = "Bar.ehproj"; }
    const auto file = Write(name, text);
    Write("Scenes/Default.ehscene", kValid);

    Ref<Project> loaded;
    REQUIRE_NOTHROW(loaded = Project::Load(file));
    CHECK_FALSE(loaded);

    REQUIRE_NOTHROW(loaded = Project::LoadOrCreate(Root));
    REQUIRE(loaded);
    CHECK(loaded->GetProjectFilePath() == Root / "Game.ehproj");
    CHECK(ReadFile(file.string() + ".bak") == text);
    CHECK(Project::Load(Root / "Game.ehproj"));
    auto scene = loaded->OpenStartScene();
    REQUIRE(scene);
    CHECK(scene->GetName() == "Mine");
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a mistyped .ehproj name does not destroy the real one") {
    LoadWithStart("Mine.ehscene");
    const std::string text = ReadFile(Root / "Game.ehproj");
    SUBCASE("missing") {}
    SUBCASE("corrupt") { Write("Typo.ehproj", "hello"); }
    auto project = Project::LoadOrCreate(Root / "Typo.ehproj");
    REQUIRE(project);
    CHECK(project->GetProjectFilePath() == Root / "Game.ehproj");
    CHECK(project->GetConfig().StartScene == "Mine.ehscene");
    CHECK(ReadFile(Root / "Game.ehproj") == text);
    CHECK_FALSE(fs::exists(Root / "Game.ehproj.bak"));
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a path below an ordinary file gives no project instead of a crash") {
    const auto file = Write("x.ehscene", kValid);
    Ref<Project> project;
    REQUIRE_NOTHROW(project = Project::LoadOrCreate(file));
    CHECK_FALSE(project);
    CHECK(Project::GetActive() == Previous);
    CHECK(ReadFile(file) == kValid);
}

#ifndef ECHELON_PLATFORM_WINDOWS
TEST_CASE_FIXTURE(Fixture, "SaveSafety: a read-only project loads without its missing folders") {
    if (geteuid() == 0) return;   // root ignores the mode
    Write("Scenes/Main.ehscene", kValid);
    Write("Scenes/Main.ehscene.meta", "Handle: 6ba7b811-9dad-11d1-80b4-00c04fd430c8\nType: Scene\n");
    std::string text = "Project:\n  Name: Game\n  StartScene: Main.ehscene\n";
    bool loads = true;
    SUBCASE("valid")     {}
    SUBCASE("malformed") { text = "hello"; loads = false; }
    const auto file = Write("Game.ehproj", text);

    fs::permissions(Root, fs::perms(0555));
    Ref<Project> project;
    CHECK_NOTHROW(project = Project::LoadOrCreate(Root));
    fs::permissions(Root, fs::perms(0755));   // or TempDir can't clean up

    CHECK(static_cast<bool>(project) == loads);
    CHECK(ReadFile(file) == text);
    if (project) CHECK(project->OpenStartScene()->GetName() == "Mine");
}
#endif

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a relative project path gives absolute asset paths") {
    LoadWithStart("");
    struct RestoreCwd {
        fs::path Old = fs::current_path();
        ~RestoreCwd() { fs::current_path(Old); }
    } restore;
    fs::current_path(Root);

    Ref<Project> project;
    SUBCASE("bare file name") { REQUIRE_NOTHROW(project = Project::Load("Game.ehproj")); }
    SUBCASE("folder")         { REQUIRE_NOTHROW(project = Project::LoadOrCreate(".")); }
    REQUIRE(project);
    CHECK(project->GetAssetsDirectory().is_absolute());
    CHECK(fs::equivalent(project->GetRootDirectory(), Root));
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a project saves to the file it was loaded from, whatever its Name") {
    std::string name;
    SUBCASE("other name") { name = "Foo"; }
    SUBCASE("a path")     { name = "../evil"; }
    const auto file = Write("Bar.ehproj", "Project:\n  Name: " + name + "\n");
    auto project = Project::Load(file);
    REQUIRE(project);
    project->GetConfig().StartScene = "New.ehscene";
    REQUIRE(project->Save());
    CHECK(project->GetProjectFilePath() == file);
    CHECK(ReadFile(file).find("New.ehscene") != std::string::npos);
    CHECK_FALSE(fs::exists(Root / "Foo.ehproj"));
    CHECK_FALSE(fs::exists(Dir.Path() / "evil.ehproj"));
}

TEST_CASE_FIXTURE(Fixture, "SaveSafety: a log file that can't be opened is skipped") {
    fs::create_directories(Root);
    Ref<Sink> sink;
    REQUIRE_NOTHROW(sink = FileSink(Root));   // a folder can't be opened as a log
    REQUIRE(sink);
    CHECK_NOTHROW(sink->flush());
}
