#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Platform/OS.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "MaterialEdits.hpp"
#include "Recovery.hpp"

#include "Echelon/Asset/AssetMetadata.hpp"
#include "Echelon/Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Scene/Scene.hpp"

#include "yaml-cpp/yaml.h"

#include <functional>

namespace {
    int NewerWarnings(uint64_t after) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(after, entries);
        int n = 0;
        for (const auto& e : entries)
            if (e.Message.find("newer version") != std::string::npos) ++n;
        return n;
    }

    /** @brief One kind of saved file: what a 0.1.0 one holds, and how it is opened and saved again. */
    struct Kind {
        const char* Name;
        const char* Old;
        std::function<bool(const fs::path&)> Open;
        std::function<bool(const fs::path&)> Save;   // null: the engine only reads it
        int Newest = kFileVersion;                   // newest version of this kind the build reads
    };

    std::vector<Kind> Kinds() {
        const auto material = [](const fs::path& f) { return MaterialImporter().Import(ImportContext(f)).GetAs<Material>(); };
        const auto templ = [](const fs::path& f) {
            return MaterialTemplateImporter().Import(ImportContext(f)).GetAs<MaterialTemplate>();
        };
        return {
            { "a.ehscene", "Scene: Old\nEntities: []\n",
              [](const fs::path& f) { return SceneSerializer(CreateRef<Scene>()).Deserialize(f); },
              [](const fs::path& f) { return SceneSerializer(CreateRef<Scene>("Mine")).Serialize(f); },
              kSceneFileVersion },
            { "a.ehmaterial", "Material:\n  Template: x\n",
              [=](const fs::path& f) { return material(f) != nullptr; },
              [](const fs::path& f) { return SaveMaterial(CreateRef<Material>(), f); } },
            { "a.ehmaterialtype", "MaterialTemplate:\n  Shader: x\n",
              [=](const fs::path& f) { return templ(f) != nullptr; },
              [](const fs::path& f) { return SaveMaterialTemplate(CreateRef<MaterialTemplate>(), f); } },
            { "a.meta", "Handle: 6376c918-9e30-4ce2-9960-05f57051288e\nType: Scene\n",
              [](const fs::path& f) { return LoadMeta(f).has_value(); },
              [](const fs::path& f) { return SaveMeta(AssetMetadata{}, f); } },
            { "a.ehpipeline", "RenderPipeline:\n  passes: []\n",
              [](const fs::path& f) { return RenderPipelineImporter().Import(ImportContext(f)).IsSuccess(); }, nullptr },
        };
    }
}

TEST_CASE("File version: old and current files load quietly and unchanged, newer ones are kept before a save") {
    TempDir dir;
    const std::string current = "Version: " + std::to_string(kFileVersion) + "\n";

    for (const Kind& kind : Kinds()) {
        CAPTURE(kind.Name);
        const std::string name = kind.Name;

        for (const std::string& text : { std::string(kind.Old), current + kind.Old }) {
            const auto file = dir.Write(name, text);
            const uint64_t before = LogBuffer::Get().LatestSeq();
            CHECK(kind.Open(file));
            CHECK(NewerWarnings(before) == 0);
            CHECK(Recovery::Read(file) == text);
            if (!kind.Save) continue;
            REQUIRE(kind.Save(file));
            CHECK(Recovery::Read(file).starts_with(current));
            CHECK_FALSE(fs::exists(file.string() + ".bak"));
        }

        // A version this build can't read counts as newer.
        const std::string next = "Version: " + std::to_string(kind.Newest + 1) + "\n";
        for (const char* version : { next.c_str(), "Version: 1.5\n", "Version: ~\n" }) {
            CAPTURE(version);
            const std::string text = version + std::string(kind.Old) + "Unknown: kept\n";
            const auto file = dir.Write(name, text);
            const fs::path backup = file.string() + ".bak";
            fs::remove(backup);
            const uint64_t before = LogBuffer::Get().LatestSeq();
            CHECK(kind.Open(file));
#ifndef ECHELON_DIST
            CHECK(NewerWarnings(before) == 1);
#endif
            CHECK(Recovery::Read(file) == text);
            CHECK_FALSE(fs::exists(backup));
            if (!kind.Save) continue;
            REQUIRE(kind.Save(file));
            CHECK(Recovery::Read(backup) == text);
            REQUIRE(kind.Save(file));
            CHECK_FALSE(fs::exists(file.string() + ".bak1"));
        }
    }
}

TEST_CASE("File version: a newer file that cannot be backed up is not overwritten") {
    TempDir dir;
    const std::string text = "Version: 3\nScene: Theirs\nEntities: []\n";
    const auto file = dir.Write("a.ehscene", text);
    for (int i = 0; i < 1000; ++i)   // every backup name taken
        fs::create_directory(file.string() + ".bak" + (i ? std::to_string(i) : ""));
    CHECK_FALSE(SceneSerializer(CreateRef<Scene>()).Serialize(file));
    CHECK(Recovery::Read(file) == text);
}

TEST_CASE("File version: the project file, its seeded pipeline and the recovery list carry it") {
    TempDir dir;
    const Ref<Project> previous = Project::GetActive();
    const std::string current = "Version: " + std::to_string(kFileVersion);
    const auto root = dir.Path() / "Game";
    auto project = Project::Create(root, "Game");
    REQUIRE(project);
    const auto file = root / "Game.ehproj";
    CHECK(Recovery::Read(file).starts_with(current));
    CHECK(Recovery::Read(root / "Assets/Pipelines/Forward.ehpipeline").find("\n" + current) != std::string::npos);

    // SetRenderer keeps unknown keys, so it keeps the newer version with them.
    const std::string newer = "Version: 2\nProject:\n  Name: Game\nUnknown: kept\n";
    dir.Write("Game/Game.ehproj", newer);
    project = Project::Load(file);
    REQUIRE(project);
    CHECK(Recovery::Read(file) == newer);
    REQUIRE(project->SetRenderer("Toon"));
    CHECK(Recovery::Read(file).starts_with("Version: 2"));
    CHECK(Recovery::Read(file).find("Unknown: kept") != std::string::npos);
    CHECK(Recovery::Read(file.string() + ".bak") == newer);
    REQUIRE(project->Save());
    CHECK(Recovery::Read(file).starts_with(current));
    CHECK(Recovery::Read(file.string() + ".bak1").find("Unknown: kept") != std::string::npos);

    // A recovery list: written with the version; a newer one is reported, so the editor keeps the folder.
    project->NewScene("Unsaved")->AddEntity("Thing");
    MaterialEdits edits;
    const auto folder = dir.Path() / "recovery";
    REQUIRE(Recovery::Write(folder, *project, edits));
    const std::string manifest = Recovery::Read(folder / Recovery::kManifest);
    CHECK(manifest.starts_with(current));
    Ref<Scene> restored;
    CHECK(Recovery::Restore(folder, *project, edits, restored).empty());
    std::ofstream(folder / Recovery::kManifest) << "Version: 2\n" + manifest.substr(manifest.find('\n') + 1);
    restored.reset();
    CHECK(Recovery::Restore(folder, *project, edits, restored).find("newer version") != std::string::npos);
    CHECK(restored);

    Project::SetActive(previous);
}

TEST_CASE("File version: the shipped files are in the current format") {
    int checked = 0;
    for (const char* folder : { "DefaultProject", "Renderers" })
        for (const auto& entry : fs::recursive_directory_iterator(fs::path(ECHELON_REPO_DIR) / folder)) {
            const std::string ext = entry.path().extension().string();
            if (ext != ".ehproj" && ext != ".ehscene" && ext != ".ehmaterial" && ext != ".ehmaterialtype" &&
                ext != ".ehpipeline") continue;
            CAPTURE(entry.path());
            const YAML::Node file = YAML::LoadFile(entry.path().string());
            bool scripted = false;   // only a scene with scripts is the newer version
            for (const auto& entity : file["Entities"]) scripted |= static_cast<bool>(entity["ScriptComponent"]);
            CHECK(file["Version"].as<int>(0) == (scripted ? kSceneFileVersion : kFileVersion));
            ++checked;
        }
    CHECK(checked >= 19);
}
