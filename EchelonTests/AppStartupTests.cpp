#include <doctest.h>

// Only Linux lets a test move the per-user folders (XDG_*_HOME).
#ifdef ECHELON_PLATFORM_LINUX

#include "Echelon/Platform/OS.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "CommandLine.hpp"
#include "StartupProject.hpp"
#include "TempDir.hpp"
#include "TempRenderer.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Importers/Material/MaterialImporter.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "Renderer/RendererService.hpp"
#include "Scene/Scene.hpp"

#include <algorithm>
#include <cstdlib>
#include <fcntl.h>
#include <iterator>
#include <map>
#include <optional>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace {
    std::string ReadText(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }

    /** Per-user folders in a TempDir, an importer for scenes, and the old active project afterwards. */
    struct UserFixture {
        TempDir      Dir;
        Ref<Project> Previous = Project::GetActive();
        fs::path     Cwd      = fs::current_path();
        std::map<std::string, std::optional<std::string>> Old;

        UserFixture() {
            AssetManager::Get().RegisterImporter(CreateRef<SceneImporter>());   // not Init(): no watcher
            Set("XDG_CONFIG_HOME", Dir.Path() / "config");
            Set("XDG_DATA_HOME", Dir.Path() / "data");
            Set("XDG_STATE_HOME", Dir.Path() / "state");
        }
        ~UserFixture() {
            for (const auto& [name, value] : Old)
                if (value) setenv(name.c_str(), value->c_str(), 1);
                else unsetenv(name.c_str());
            fs::current_path(Cwd);
            Project::SetActive(Previous);
        }

        void Set(const std::string& name, const std::string& value) {
            const char* old = std::getenv(name.c_str());
            Old.try_emplace(name, old ? std::optional<std::string>(old) : std::nullopt);
            setenv(name.c_str(), value.c_str(), 1);
        }

        void WriteProject(const std::string& folder, const std::string& name) const {
            Dir.Write(folder + "/" + name + ".ehproj", "Project:\n  Name: " + name + "\n  StartScene: Main.ehscene\n");
            Dir.Write(folder + "/Scenes/Main.ehscene", "Scene: Main\nEntities: []\n");
        }

        void WriteRecent(const std::vector<fs::path>& paths) const {
            std::string text = "Recent:\n";
            for (const auto& path : paths) text += "  - " + path.string() + "\n";
            Dir.Write("config/Echelon/recent.yaml", text);
        }

        /** A sample as a read-only install ships it. */
        fs::path ReadOnlySample() const {
            WriteProject("install/DefaultProject", "Sample");
            const fs::path sample = Dir.Path() / "install/DefaultProject";
            for (const auto& entry : fs::recursive_directory_iterator(sample))
                fs::permissions(entry, entry.is_directory() ? fs::perms(0555) : fs::perms(0444));
            fs::permissions(sample, fs::perms(0555));
            return sample;
        }

        /** So the TempDir can be deleted again. */
        static void Unlock(const fs::path& folder) {
            fs::permissions(folder, fs::perms(0755));
            for (const auto& entry : fs::directory_iterator(folder))
                if (entry.is_directory()) Unlock(entry);
        }
    };

    struct ArgsResult { std::optional<int> Exit; std::string Out, Err; };
    ArgsResult Check(std::vector<std::string> args) {
        std::vector<char*> argv{ const_cast<char*>("EchelonEditor") };
        for (auto& arg : args) argv.push_back(arg.data());
        std::ostringstream out, err;
        const auto exit = CheckEditorArgs({ static_cast<int>(argv.size()), argv.data() }, out, err);
        return { exit, out.str(), err.str() };
    }

    /** Exit code of a child process that calls OS::Relaunch({ args }). */
    int RelaunchInChild(const std::vector<std::string>& args) {
        const pid_t child = fork();
        if (child == 0) {
            const int null = open("/dev/null", O_WRONLY);
            dup2(null, 1);
            OS::Relaunch(args);
            _exit(99);
        }
        int status = 0;
        waitpid(child, &status, 0);
        return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
}

// ---------------------------------------------------------------- project path

TEST_CASE_FIXTURE(UserFixture, "AppStartup: a new project is named after its folder however the path is written") {
    fs::create_directories(Dir.Path() / "Game");
    fs::current_path(Dir.Path() / "Game");
    std::string path, name = "Game";
    SUBCASE(".")              { path = "."; }
    SUBCASE("./")             { path = "./"; }
    SUBCASE("trailing slash") { path = (Dir.Path() / "Game/").string(); }
    SUBCASE("two slashes")    { path = "../Game//"; }
    SUBCASE("new folder")     { path = "Sub/"; name = "Sub"; }
    SUBCASE("new folder/.")   { path = "Sub/./"; name = "Sub"; }
    SUBCASE("new folder/..")  { path = "Sub/../"; }
    CAPTURE(path);
    auto project = Project::LoadOrCreate(path);
    REQUIRE(project);
    CHECK(project->GetConfig().Name == name);
    CHECK(project->GetRootDirectory().filename() == name);
    CHECK(fs::exists(project->GetRootDirectory() / (name + ".ehproj")));
}

// ---------------------------------------------------------------- command line

TEST_CASE("AppStartup: --help and --version answer, other options are refused") {
    CHECK(Check({ "--help" }).Exit == 0);
    CHECK(Check({ "--help" }).Out.find("Usage") != std::string::npos);
    CHECK(Check({ "--version" }).Exit == 0);
    CHECK(Check({ "--version" }).Out == std::string("Echelon Editor ") + kVersion + "\n");
    CHECK(Check({ "MyGame", "--version" }).Exit == 0);
    for (const std::string option : { "-h", "--foo", "-", "--" }) {
        CAPTURE(option);
        const auto refused = Check({ option });
        REQUIRE(refused.Exit);
        CHECK(*refused.Exit != 0);
        CHECK(refused.Out.empty());
        CHECK(refused.Err.find(option) != std::string::npos);
        CHECK(Check({ "MyGame", option }).Exit == refused.Exit);
    }
    CHECK(Check({ "" }).Exit == 2);
    CHECK(Check({ "" }).Err.find("empty") != std::string::npos);
    CHECK_FALSE(Check({}).Exit);
    CHECK_FALSE(Check({ "./--foo" }).Exit);
    CHECK_FALSE(Check({ "My-Game" }).Exit);
}

// ---------------------------------------------------------------- launch without a project

TEST_CASE_FIXTURE(UserFixture, "AppStartup: without a recent project a writable copy of the sample opens") {
    const fs::path sample = ReadOnlySample();
    const fs::path mine   = Dir.Path() / "data/Echelon/DefaultProject";

    auto project = OpenStartupProject(sample);
    Unlock(sample);
    REQUIRE(project);
    CHECK(project->GetRootDirectory() == mine);
    CHECK(project->GetConfig().Name == "Sample");
    REQUIRE(project->OpenStartScene());
    CHECK(project->SaveScene());
    CHECK(project->SetRenderer("Toon"));
    CHECK(std::distance(fs::directory_iterator(mine.parent_path()), {}) == 1);   // no temporary folder left

    const std::string edited = ReadText(mine / "Sample.ehproj");
    REQUIRE(OpenStartupProject(sample));
    CHECK(ReadText(mine / "Sample.ehproj") == edited);   // the second launch copied nothing
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: the most recent project opens, or else the sample") {
    WriteProject("install/DefaultProject", "Sample");
    WriteProject("Older", "Older");
    WriteProject("Latest", "Latest");
    WriteRecent({ Dir.Path() / "Latest", Dir.Path() / "Older" });
    const fs::path file = Dir.Path() / "Latest/Latest.ehproj";

    std::string expected = "Sample";
    SUBCASE("loads")   { expected = "Latest"; }
    SUBCASE("missing") { fs::remove_all(Dir.Path() / "Latest"); }
    SUBCASE("broken")  { std::ofstream(file) << "not a project"; }
    SUBCASE("in the install folder") { WriteRecent({ RendererLoader::ExecutableDir() / "DefaultProject", Dir.Path() / "Older" }); expected = "Older"; }

    const std::string before = ReadText(file);
    auto project = OpenStartupProject(Dir.Path() / "install/DefaultProject");
    REQUIRE(project);
    CHECK(project->GetConfig().Name == expected);
    CHECK(ReadText(file) == before);
    CHECK_FALSE(fs::exists(file.string() + ".bak"));
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: when the place of the sample copy is taken, the original opens with a message") {
    WriteProject("install/DefaultProject", "Sample");
    const fs::path mine = Dir.Path() / "data/Echelon/DefaultProject";
    SUBCASE("a file")          { Dir.Write("data/Echelon/DefaultProject", "precious"); }
    SUBCASE("a dangling link") {
        fs::create_directories(mine.parent_path());
        fs::create_symlink(Dir.Path() / "gone", mine);
    }
    const auto type = fs::symlink_status(mine).type();
    const uint64_t seq = LogBuffer::Get().LatestSeq();
    auto project = OpenStartupProject(Dir.Path() / "install/DefaultProject");
    REQUIRE(project);
    CHECK(project->GetRootDirectory() == Dir.Path() / "install/DefaultProject");
    CHECK(fs::symlink_status(mine).type() == type);
    CHECK_FALSE(fs::exists(Dir.Path() / "gone"));
    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(seq, entries);
    CHECK(std::any_of(entries.begin(), entries.end(), [&](const LogEntry& entry) {
        return entry.Level == LogLevel::Error && entry.Message.find(mine.string()) != std::string::npos;
    }));
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: recent projects skip the shipped sample but keep every project of the user") {
    const TempRenderer inside("RecentTestFolder");   // any folder below the executable's
    const fs::path sample = RendererLoader::ExecutableDir() / "DefaultProject";
    const fs::path gone   = Dir.Path() / "unplugged";
    const fs::path file   = Dir.Path() / "config/Echelon/recent.yaml";
    WriteRecent({ sample, inside.Folder(), gone });

    RecentProjects recent;
    recent.Load();
    CHECK(recent.Latest() == inside.Folder());
    CHECK(recent.Get() == std::vector<fs::path>{ inside.Folder() });
    recent.Add(sample);
    recent.Add(Dir.Path());
    CHECK(recent.Get() == std::vector<fs::path>{ Dir.Path(), inside.Folder() });
    CHECK(ReadText(file).find(gone.string()) != std::string::npos);   // may be back tomorrow
    CHECK(ReadText(file).find(sample.string()) == std::string::npos);
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: in a read-only install folder a project is skipped with a warning, not deleted") {
    if (geteuid() == 0) return;   // root ignores the mode
    const TempRenderer inside("RecentTestFolder");
    const fs::path install = RendererLoader::ExecutableDir();
    WriteRecent({ inside.Folder(), Dir.Path() });
    const uint64_t seq = LogBuffer::Get().LatestSeq();

    RecentProjects recent;
    struct Lock {
        fs::path  Folder;
        fs::perms Old = fs::status(Folder).permissions();
        ~Lock() { fs::permissions(Folder, Old); }
    };
    {
        const Lock lock{ install };
        fs::permissions(install, fs::perms(0555));
        recent.Load();
        recent.Add(inside.Folder());
        recent.Add(Dir.Path());
    }
    CHECK(recent.Latest() == Dir.Path());
    CHECK(recent.Get() == std::vector<fs::path>{ Dir.Path() });
    CHECK(ReadText(Dir.Path() / "config/Echelon/recent.yaml").find(inside.Folder().string()) != std::string::npos);
#ifndef ECHELON_DIST
    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(seq, entries);
    CHECK(std::any_of(entries.begin(), entries.end(), [&](const LogEntry& entry) {
        return entry.Level == LogLevel::Warn && entry.Message.find(inside.Folder().string()) != std::string::npos;
    }));
#else
    (void)seq;
#endif
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: an unreadable list of recent projects is kept as a backup") {
    const std::string text = "Recent:\n  - /games/A\n  - [oops]\n  - /games/B\n";
    const fs::path file = Dir.Write("config/Echelon/recent.yaml", text);
    RecentProjects recent;
    recent.Load();
    recent.Add(Dir.Path());
    CHECK(ReadText(file.string() + ".bak") == text);
    CHECK(ReadText(file).find(Dir.Path().string()) != std::string::npos);
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: a new project's pipeline is writable even if the template is not") {
    const auto preset = Dir.Write("Preset.ehpipeline", "# preset\n");
    fs::permissions(preset, fs::perms(0444));
    REQUIRE(Project::Create(Dir.Path() / "New", "New", preset));
    const fs::path pipeline = Dir.Path() / "New/Assets/Pipelines/Forward.ehpipeline";
    CHECK(ReadText(pipeline) == "# preset\n");
    CHECK((fs::status(pipeline).permissions() & fs::perms::owner_write) != fs::perms::none);
}

// ---------------------------------------------------------------- OS folders and relaunch

TEST_CASE_FIXTURE(UserFixture, "AppStartup: per-user folders follow the XDG variables") {
    CHECK(OS::GetUserDataDir() == Dir.Path() / "data/Echelon");
    CHECK(OS::GetUserStateDir() == Dir.Path() / "state/Echelon");
    CHECK(fs::is_directory(Dir.Path() / "state/Echelon"));

    Set("HOME", Dir.Path() / "home");
    Set("XDG_DATA_HOME", "relative");   // invalid by the spec
    Set("XDG_STATE_HOME", "");
    CHECK(OS::GetUserDataDir() == Dir.Path() / "home/.local/share/Echelon");
    CHECK(OS::GetUserStateDir() == Dir.Path() / "home/.local/state/Echelon");
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: Relaunch starts the AppImage we run from, without its old environment") {
    const fs::path out   = Dir.Path() / "out";
    const fs::path image = Dir.Write("My App.AppImage", "#!/bin/sh\nprintf '<%s>' \"$@\" > '" + out.string() +
                                     "'\necho >> '" + out.string() + "'\n/usr/bin/env >> '" + out.string() + "'\n");
    fs::permissions(image, fs::perms(0755));
    const std::string mount = RendererLoader::ExecutableDir().string();
    Set("APPIMAGE", image);
    Set("OWD", "/somewhere");
    Set("ARGV0", "./My App.AppImage");
    Set("ECHELON_TEST_ONLY_MOUNT", mount + "/usr/lib:");
    Set("ECHELON_TEST_MIXED", mount + "/usr/lib:/opt/lib:" + mount + "-other/lib");
    Set("ECHELON_TEST_KEPT", "a::b");

    SUBCASE("running from its mount") {
        SUBCASE("plain")          { Set("APPDIR", mount); }
        SUBCASE("trailing slash") { Set("APPDIR", mount + "/"); }
        // --version: if this executable is started by mistake, doctest prints it and exits instead of running all tests.
        CHECK(RelaunchInChild({ "/games/My Game", "--version" }) == 0);
        const std::string result = ReadText(out);
        CHECK(result.starts_with("</games/My Game><--version>\n"));
        for (const char* gone : { "\nAPPIMAGE=", "\nAPPDIR=", "\nOWD=", "\nARGV0=", "\nECHELON_TEST_ONLY_MOUNT=" }) {
            CAPTURE(gone);
            CHECK(result.find(gone) == std::string::npos);
        }
        CHECK(result.find("\nECHELON_TEST_MIXED=/opt/lib:" + mount + "-other/lib\n") != std::string::npos);
        CHECK(result.find("\nECHELON_TEST_KEPT=a::b\n") != std::string::npos);
    }
    SUBCASE("the variables belong to another AppImage") {
        Set("APPDIR", mount + "-other");
        CHECK(RelaunchInChild({ "--version" }) == 0);   // doctest's own: this executable was started again
        CHECK_FALSE(fs::exists(out));
    }
}

// ---------------------------------------------------------------- scenes changed on disk

TEST_CASE_FIXTURE(UserFixture, "AppStartup: saving over a scene that changed on disk keeps the other version") {
    WriteProject("Game", "Game");
    const fs::path scene  = Dir.Path() / "Game/Scenes/Main.ehscene";
    const fs::path backup = scene.string() + ".bak";
    auto project = Project::Open(Dir.Path() / "Game");
    REQUIRE(project);
    REQUIRE(project->OpenStartScene());

    // Our own saves are not changes.
    REQUIRE(project->SaveScene());
    project->GetCurrentScene()->AddEntity("Mine");
    REQUIRE(project->SaveScene());
    CHECK_FALSE(fs::exists(backup));

    const auto time = fs::last_write_time(scene);
    const std::string theirs = "Scene: Theirs\nEntities: []\n";
    std::ofstream(scene) << theirs;
    fs::last_write_time(scene, time);   // the time alone must not decide
    const uint64_t seq = LogBuffer::Get().LatestSeq();

    SUBCASE("backed up, and said so") {
        REQUIRE(project->SaveScene());
        CHECK(ReadText(backup) == theirs);
        CHECK(ReadText(scene).find("Mine") != std::string::npos);
#ifndef ECHELON_DIST
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(seq, entries);
        CHECK(std::any_of(entries.begin(), entries.end(), [&](const LogEntry& entry) {
            return entry.Level == LogLevel::Warn && entry.Message.find(backup.string()) != std::string::npos;
        }));
#else
        (void)seq;
#endif
        REQUIRE(project->SaveScene());
        CHECK_FALSE(fs::exists(scene.string() + ".bak1"));
    }
    SUBCASE("deleted: nothing to keep") {
        fs::remove(scene);
        REQUIRE(project->SaveScene());
        CHECK_FALSE(fs::exists(backup));
    }
    SUBCASE("not saved when the backup fails") {
        fs::permissions(scene.parent_path(), fs::perms(0555));
        const bool saved = geteuid() != 0 && project->SaveScene();   // root ignores the mode
        fs::permissions(scene.parent_path(), fs::perms(0755));
        CHECK_FALSE(saved);
        CHECK(ReadText(scene) == theirs);
    }
}

TEST_CASE_FIXTURE(UserFixture, "AppStartup: a new project's first save makes no backup, a scene never read gets one") {
    auto project = Project::Create(Dir.Path() / "New", "New");
    REQUIRE(project);
    REQUIRE(project->SaveScene());
    const fs::path scenes = Dir.Path() / "New/Scenes";
    CHECK_FALSE(fs::exists(scenes / "Default.ehscene.bak"));

    std::ofstream(scenes / "Other.ehscene") << "precious";
    REQUIRE(project->SaveSceneAs("Other.ehscene"));
    CHECK(ReadText(scenes / "Other.ehscene.bak") == "precious");
}

// ---------------------------------------------------------------- shipped renderer files

TEST_CASE_FIXTURE(UserFixture, "AppStartup: a renderer's own files get a fixed handle and no .meta") {
    auto& assets = AssetManager::Get();
    assets.RegisterImporter(CreateRef<MaterialImporter>());
    WriteProject("Game", "Game");
    REQUIRE(Project::Open(Dir.Path() / "Game"));

    TempRenderer renderer("StartupTestRenderer");
    const fs::path shipped = renderer.Folder() / "Shaders/Look.ehmaterial";
    std::ofstream(shipped) << "Material:\n  Template: x\n";
    Renderer::Get().Select("StartupTestRenderer");
    const UUID handle = assets.GetHandle("shader:Look.ehmaterial");
    CHECK(handle == UUID::FromName("renderer:StartupTestRenderer/Look.ehmaterial"));
    CHECK_FALSE(fs::exists(shipped.string() + ".meta"));

    // A project file must not take the handle over.
    Dir.Write("Game/Assets/Fake.ehmaterial", "Material:\n  Template: y\n");
    Dir.Write("Game/Assets/Fake.ehmaterial.meta", "Handle: " + handle.ToString() + "\nType: Material\n");
    CHECK(assets.GetHandle("Fake.ehmaterial") != handle);
    Renderer::Get().Shutdown();
}

#endif
