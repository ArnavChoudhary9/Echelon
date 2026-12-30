#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Platform/OS.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "MaterialEdits.hpp"
#include "Recovery.hpp"
#include "StartupProject.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Importers/Scene/SceneImporter.hpp"
#include "Echelon/Scene/Scene.hpp"
#include "Echelon/Scene/SceneAssets.hpp"

#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {
    const std::string kFile = "Material:\n  Template: x\n  Params:\n    Metallic: { Type: Float, Value: [0.25] }\n";

    std::string Text(const fs::path& path) { return Recovery::Read(path); }

    float Metallic(const Ref<Material>& m) { return m->Params.at("Metallic").Data[0]; }

    void Set(const Ref<Material>& m, float value) {
        m->Params["Metallic"] = MaterialParam::Make(value);
        m->Invalidate();
    }

    struct Fixture {
        TempDir      Dir;
        Ref<Project> Previous = Project::GetActive();
        Ref<Project> Game;
        fs::path     File;
        UUID         Handle;

        Fixture() {
            auto& assets = AssetManager::Get();
            assets.RegisterImporter(CreateRef<SceneImporter>());
            assets.RegisterImporter(CreateRef<MaterialImporter>());
            Game   = Project::Create(Dir.Path() / "Game", "Game");
            File   = Dir.Write("Game/Assets/Materials/a.ehmaterial", kFile);
            Handle = assets.GetHandle("Materials/a.ehmaterial");
        }
        ~Fixture() { Project::SetActive(Previous); }

        Ref<Material> Load() const { return AssetManager::Get().GetAssetAs<Material>(Handle); }
    };
}

TEST_CASE_FIXTURE(Fixture, "MaterialEdits: a save writes only changed materials and backs up a foreign change") {
    const auto material = Load();
    REQUIRE(material);
    MaterialEdits edits;
    std::string error;

    Set(material, 0.5f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    CHECK(edits.Unsaved() == "a.ehmaterial");
    REQUIRE(edits.SaveAll(error));
    CHECK(edits.Unsaved().empty());
    CHECK(Text(File).find("0.5") != std::string::npos);
    CHECK_FALSE(fs::exists(File.string() + ".bak"));

    // Another program changes the file while there are unsaved edits.
    Set(material, 0.75f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    const std::string theirs = kFile + "# theirs\n";
    std::ofstream(File) << theirs;
    CHECK_FALSE(AssetManager::Get().ReloadAsset(Handle));
    CHECK(Metallic(material) == 0.75f);
    REQUIRE(edits.SaveAll(error));
    CHECK(Text(File.string() + ".bak") == theirs);
    CHECK(Text(File).find("0.75") != std::string::npos);

    // Without unsaved edits the file wins.
    std::ofstream(File) << kFile;
    REQUIRE(AssetManager::Get().ReloadAsset(Handle));
    CHECK(Metallic(material) == 0.25f);
}

TEST_CASE_FIXTURE(Fixture, "MaterialEdits: Play's changes are never saved and Stop takes them back") {
    const auto material = Load();
    MaterialEdits edits;
    std::string error;

    const auto before = MaterialEdits::Copy(material);
    Set(material, 0.9f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial", before);
    REQUIRE(edits.SaveAll(error));
    CHECK(Text(File) == kFile);
    edits.EndPlay();
    CHECK(Metallic(material) == 0.25f);
    CHECK(edits.Unsaved().empty());

    // An edit from before Play is what Ctrl+S during Play writes, and Stop returns to it.
    Set(material, 0.5f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    const auto edited = MaterialEdits::Copy(material);
    Set(material, 0.9f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial", edited);
    REQUIRE(edits.SaveAll(error));
    CHECK(Text(File).find("0.5") != std::string::npos);
    CHECK(Metallic(material) == 0.9f);
    edits.EndPlay();
    CHECK(Metallic(material) == 0.5f);
    CHECK(edits.Unsaved().empty());
}

TEST_CASE_FIXTURE(Fixture, "Recovery: unsaved work is copied aside and restored into memory only") {
    const fs::path folder = Recovery::New(Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory()));
    const fs::path scene  = Game->GetCurrentScenePath();
    const std::string sceneText = Text(scene);
    const auto material = Load();
    MaterialEdits edits;

    CHECK_FALSE(Recovery::Write(folder, *Game, edits));   // nothing unsaved
    CHECK_FALSE(fs::exists(folder));
    CHECK(Recovery::Folder({}, Game->GetRootDirectory()).empty());

    Game->GetCurrentScene()->AddEntity("Unsaved");
    Set(material, 0.5f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    REQUIRE(Recovery::Write(folder, *Game, edits));
    CHECK(fs::exists(folder));
    CHECK(Text(scene) == sceneText);
    CHECK(Text(File) == kFile);

    // The next run: everything comes back from disk, then from the copies.
    Set(material, 0.25f);
    material->Unsaved = false;
    REQUIRE(Game->OpenScene(scene));
    MaterialEdits restored;
    Ref<Scene> back;
    CHECK(Recovery::Restore(folder, *Game, restored, back) == "");
    REQUIRE(back);
    CHECK(Game->GetCurrentScene() == back);
    CHECK(Metallic(material) == 0.5f);
    CHECK(restored.Unsaved() == "a.ehmaterial");
    CHECK(Text(scene) == sceneText);
    CHECK(Text(File) == kFile);

    // The first save keeps what it replaces.
    std::string error;
    REQUIRE(Game->SaveScene());
    REQUIRE(restored.SaveAll(error));
    CHECK(Text(scene.string() + ".bak") == sceneText);
    CHECK(Text(File.string() + ".bak") == kFile);
    CHECK(Text(scene).find("Unsaved") != std::string::npos);

    Recovery::Discard(folder);
    CHECK_FALSE(fs::exists(folder));
}

TEST_CASE_FIXTURE(Fixture, "Recovery: another editor of the project leaves a crashed one's copy alone") {
    const fs::path base = Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory());
    const fs::path crashed = Recovery::New(base), other = Recovery::New(base);
    CHECK(crashed != other);
    Game->GetCurrentScene()->AddEntity("Unsaved");
    REQUIRE(Recovery::Write(crashed, *Game, {}));

    REQUIRE(Game->SaveScene());   // the other editor saves, then crashes with nothing unsaved
    CHECK_FALSE(Recovery::Write(other, *Game, {}));
    CHECK(Recovery::Find(base) == crashed);

    CHECK(Recovery::SetAside(crashed) != crashed);
    CHECK(Recovery::Find(base).empty());
}

TEST_CASE_FIXTURE(Fixture, "Recovery: a deleted material's edits are kept, and only a whole copy replaces the restored one") {
    const fs::path base = Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory());
    const fs::path first = Recovery::New(base), second = Recovery::New(base);
    const auto material = Load();
    MaterialEdits edits;
    Set(material, 0.5f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    fs::remove(File);
    REQUIRE(Recovery::Write(first, *Game, edits));
    CHECK(Text(first / "material0.ehmaterial").find("0.5") != std::string::npos);

    Ref<Scene> scene;
    MaterialEdits restored;
    CHECK(Recovery::Restore(first, *Game, restored, scene).find("a.ehmaterial") != std::string::npos);
    CHECK_FALSE(fs::exists(File));

    Game->GetCurrentScene()->AddEntity("Unsaved");
    const std::string renderer = material->RendererName;
    material->RendererName = Material::kUnreadableRenderer;   // can't be copied
    REQUIRE(Recovery::Write(second, *Game, edits, first));
    CHECK(fs::exists(first));
    material->RendererName = renderer;
    REQUIRE(Recovery::Write(Recovery::New(base), *Game, edits, first));
    CHECK_FALSE(fs::exists(first));   // everything is in the new one
}

TEST_CASE_FIXTURE(Fixture, "Recovery: empty or damaged copies change nothing and say so") {
    const fs::path base = Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory());
    const fs::path folder = Recovery::New(base);
    const auto material = Load();
    MaterialEdits edits;
    Set(material, 0.5f);
    edits.Edited(material, Handle, "Materials/a.ehmaterial");
    Game->GetCurrentScene()->AddEntity("Unsaved");
    REQUIRE(Recovery::Write(folder, *Game, edits));
    material->Unsaved = false;
    const auto live = Game->GetCurrentScene();

    std::ofstream(folder / "material0.ehmaterial", std::ios::trunc);
    std::ofstream(folder / "scene.ehscene", std::ios::trunc);
    Ref<Scene> scene;
    MaterialEdits restored;
    const std::string failed = Recovery::Restore(folder, *Game, restored, scene);
    CHECK(failed.find("a.ehmaterial") != std::string::npos);
    CHECK(failed.find(".ehscene") != std::string::npos);
    CHECK(Game->GetCurrentScene() == live);
    CHECK(Metallic(material) == 0.5f);
    CHECK(material->IsValid());
    CHECK(restored.All().empty());

    std::ofstream(folder / Recovery::kManifest, std::ios::trunc);
    CHECK(Recovery::Find(base) == folder);
    CHECK_FALSE(Recovery::Restore(folder, *Game, restored, scene).empty());
}

TEST_CASE_FIXTURE(Fixture, "Recovery: a scene without handles is not unsaved work once they are filled in") {
    const fs::path file = Dir.Write("Game/Scenes/Hand.ehscene",
        "Scene: Hand\nEntities:\n  - IDComponent:\n      ID: 11111111-1111-4111-8111-111111111111\n"
        "    MaterialComponent:\n      MaterialSource: Materials/a.ehmaterial\n");
    const auto scene = Game->OpenScene(file);
    REQUIRE(scene);
    ResolveSceneAssets(*scene);   // what drawing it does
    CHECK_FALSE(Recovery::Write(Recovery::New(Dir.Path() / "state"), *Game, {}));

    Game->NewScene("Untouched");   // no file yet, and nothing in it
    fs::remove(Game->GetCurrentScenePath());
    CHECK_FALSE(Recovery::Write(Recovery::New(Dir.Path() / "state"), *Game, {}));
}

TEST_CASE_FIXTURE(Fixture, "Recovery: what cannot be restored is reported, without throwing") {
    const fs::path folder = Recovery::Folder(Dir.Path() / "state", Game->GetRootDirectory());
    MaterialEdits edits;
    Ref<Scene> scene;
    Dir.Write("state/Recovery/bad/recovery.yaml", "Scene: [");
    CHECK_FALSE(Recovery::Restore(Dir.Path() / "state/Recovery/bad", *Game, edits, scene).empty());

    const auto outside = Dir.Write("outside.ehscene", "Scene: X\nEntities: []\n");
    fs::create_directories(folder);
    std::ofstream(folder / Recovery::kManifest) << "Scene: " << outside.string() << "\n";
    CHECK_FALSE(Recovery::Restore(folder, *Game, edits, scene).empty());
    CHECK_FALSE(scene);
}

TEST_CASE("Emissive: setting a map in the Inspector turns it on") {
    TempDir dir;
    const auto previous = Project::GetActive();
    Project::Create(dir.Path() / "Game", "Game");
    dir.Write("Game/Assets/glow.png", "png");

    Material material;
    material.Textures["u_Emissive"] = "glo";   // half typed
    ApplyEmissiveMap(material);
    CHECK(material.Params.empty());

    material.Textures["u_Emissive"] = "glow.png";
    ApplyEmissiveMap(material);
    CHECK(material.Params.at("UseEmissiveMap").Data[0] == 1.0f);
    CHECK(material.Params.at("Emissive").Data[0] == 1.0f);

    material.Textures["u_Emissive"] = "gone.png";   // valid, then retyped wrongly
    ApplyEmissiveMap(material);
    CHECK(material.Params.empty());

    material.Textures["u_Emissive"] = "glow.png";
    ApplyEmissiveMap(material);
    CHECK(material.Params.size() == 2);

    material.Textures["u_Emissive"].clear();
    ApplyEmissiveMap(material);
    CHECK(material.Params.empty());

    // A white chosen by the user survives a map that comes and goes.
    material.Params["Emissive"] = MaterialParam::Make(glm::vec4(1.0f, 1.0f, 1.0f, 0.0f));
    material.Textures["u_Emissive"] = "glow.png";
    ApplyEmissiveMap(material);
    material.Textures["u_Emissive"].clear();
    ApplyEmissiveMap(material);
    CHECK(material.Params.size() == 1);
    material.Params.clear();

    // The automatic white is still known as such after a save and reload.
    material.Textures["u_Emissive"] = "glow.png";
    ApplyEmissiveMap(material);
    const fs::path saved = dir.Path() / "Game/Assets/glow.ehmaterial";
    REQUIRE(SaveMaterial(CreateRef<Material>(material), saved));
    CHECK(MaterialImporter().Import(ImportContext(saved)).GetAs<Material>()->AutoEmissive);
    material.Textures["u_Emissive"].clear();
    ApplyEmissiveMap(material);
    CHECK(material.Params.empty());

    // A white chosen before any map stays.
    material.Params["Emissive"] = MaterialParam::Make(glm::vec4(1.0f, 1.0f, 1.0f, 0.0f));
    ApplyEmissiveMap(material);
    CHECK(material.Params.size() == 1);

    // A chosen colour stays.
    material.Params["Emissive"] = MaterialParam::Make(glm::vec4(0.0f, 0.5f, 0.0f, 0.0f));
    material.Textures["u_Emissive"] = "glow.png";
    ApplyEmissiveMap(material);
    CHECK(material.Params.at("Emissive").Data[1] == 0.5f);
    Project::SetActive(previous);
}

#ifndef ECHELON_PLATFORM_WINDOWS
TEST_CASE("The test crash exists in Debug builds only") {
    TempDir dir;
    const fs::path trigger = dir.Write("crash", "");
    setenv("ECHELON_TEST_CRASH_FILE", trigger.c_str(), 1);
#ifdef ECHELON_DEBUG
    CHECK(Recovery::TestCrashRequested());
#else
    CHECK_FALSE(Recovery::TestCrashRequested());
#endif
    unsetenv("ECHELON_TEST_CRASH_FILE");
}
#endif

TEST_CASE("New Project starts in the home folder when the current project is a shipped one") {
    CHECK(NewProjectLocation("/opt/ed/DefaultProject", "/opt/ed", "/d/DefaultProject", "/home/u") == "/home/u");
    CHECK(NewProjectLocation("/d/DefaultProject", "/opt/ed", "/d/DefaultProject", "/home/u") == "/home/u");
    CHECK(NewProjectLocation("/w/games/One", "/opt/ed", "/d/DefaultProject", "/home/u") == "/w/games");
    CHECK(NewProjectLocation("/opt/editor2/One", "/opt/ed", "", "/home/u") == "/opt/editor2");
    CHECK(NewProjectLocation({}, "/opt/ed", "", "/home/u") == "/home/u");
}

#ifndef ECHELON_PLATFORM_WINDOWS   // creating symlinks needs extra rights there
TEST_CASE_FIXTURE(Fixture, "Linked scene: nothing is written outside the project before it is confirmed") {
    const auto shared = Dir.Write("Shared/Broken.ehscene", "Scene: [");
    fs::create_symlink(shared, Game->GetScenesDirectory() / "Broken.ehscene");
    Game->GetConfig().StartScene = "Broken.ehscene";

    REQUIRE(Game->OpenStartScene());   // unreadable, and outside: no backup and no save yet
    CHECK_FALSE(fs::exists(shared.string() + ".bak"));
    CHECK_FALSE(Game->SaveScene());
    CHECK_FALSE(Game->SaveSceneAs("Broken.ehscene"));
    CHECK(Text(shared) == "Scene: [");
    CHECK(std::distance(fs::directory_iterator(shared.parent_path()), fs::directory_iterator{}) == 1);

    Game->ConfirmOutsideSave(fs::canonical(shared));
    REQUIRE(Game->SaveScene());
    CHECK(Text(shared) != "Scene: [");
}

TEST_CASE_FIXTURE(Fixture, "Linked project file: it is not rewritten") {
    const fs::path file = Game->GetProjectFilePath();
    const fs::path shared = Dir.Path() / "Shared/Game.ehproj";
    fs::create_directories(shared.parent_path());
    fs::rename(file, shared);
    fs::create_symlink(shared, file);
    const std::string before = Text(shared);
    const auto project = Project::Load(file);
    REQUIRE(project);
    CHECK_FALSE(project->SetRenderer("Toon"));
    CHECK_FALSE(project->Save());
    CHECK(Text(shared) == before);
    CHECK(project->GetConfig().Renderer != "Toon");
}

TEST_CASE("Linked folders: opening or creating a project writes nothing through them") {
    TempDir dir;
    const auto previous = Project::GetActive();
    const fs::path shared = dir.Path() / "Shared";
    fs::create_directories(shared / "Scenes");
    fs::create_directories(shared / "Assets");
    fs::create_directories(dir.Path() / "Game");
    fs::create_symlink(shared / "Scenes", dir.Path() / "Game/Scenes");
    fs::create_symlink(shared / "Assets", dir.Path() / "Game/Assets");

    const auto project = Project::LoadOrCreate(dir.Path() / "Game");
    REQUIRE(project);
    CHECK(fs::is_empty(shared / "Scenes"));
    CHECK(fs::is_empty(shared / "Assets"));
    project->OpenStartScene();
    CHECK_FALSE(project->SaveScene());

    // + New in a linked folder.
    bool wrote = false;
    const auto error = WriteInProject(project->GetAssetsDirectory() / "New.ehmaterial", [&] { return wrote = true; });
    CHECK(error.find("outside") != std::string::npos);
    CHECK_FALSE(wrote);

    // Assets behind the link are refused altogether, so there is nothing to save back there.
    dir.Write("Shared/Assets/a.ehmaterial", kFile);
    AssetManager::Get().RegisterImporter(CreateRef<MaterialImporter>());
    CHECK(AssetManager::Get().GetHandle("a.ehmaterial", false).IsNull());
    CHECK_FALSE(fs::exists(shared / "Assets/a.ehmaterial.meta"));
    Project::SetActive(previous);
}
#endif
