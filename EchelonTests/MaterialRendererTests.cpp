// Which renderer a material belongs to, and what comes from the renderer's folder.
#include <doctest.h>

#include "TempDir.hpp"
#include "TempRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/ECS/Entity.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Scene/Scene.hpp"
#include "Echelon/Scene/SceneAssets.hpp"

#include <sstream>

using namespace Echelon;

namespace {

    const std::string kTemplate = "MaterialTemplate:\n  Shader: ";

    /** @brief A temp project with a selected stand-in renderer that ships "Look.ehmaterialtype". */
    struct Fixture {
        TempDir      Dir;
        TempRenderer Mine{ "MaterialTestRenderer" };
        Ref<Project> Previous = Project::GetActive();
        AssetManager& Manager = AssetManager::Get();

        Fixture() {
            Manager.RegisterImporter(CreateRef<MaterialImporter>());
            Manager.RegisterImporter(CreateRef<MaterialTemplateImporter>());
            Project::Create(Dir.Path() / "Project", "Project");
            std::ofstream(Mine.Folder() / "Shaders" / "Look.ehmaterialtype") << kTemplate << "renderer\n";
            Renderer::Get().Select("MaterialTestRenderer");
        }
        ~Fixture() { Renderer::Get().Shutdown(); Project::SetActive(Previous); }

        fs::path Write(const std::string& name, const std::string& text) const {
            return Dir.Write("Project/Assets/" + name, text);
        }
    };

    std::string Text(const fs::path& file) {
        std::ostringstream out;
        out << std::ifstream(file, std::ios::binary).rdbuf();
        return out.str();
    }

    int CountLogs(uint64_t since, const std::string& text) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(since, entries);
        int count = 0;
        for (const auto& e : entries) count += e.Message.find(text) != std::string::npos;
        return count;
    }

} // namespace

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: saving keeps the Renderer key, and adds none to an older file") {
    std::string key;
    SUBCASE("older file") {}
    SUBCASE("keyed file") { key = "  Renderer: Other\n"; }

    const auto file  = Write("a.ehmaterial", "Material:\n" + key + "  Template: Look.ehmaterialtype\n");
    auto material    = Manager.GetAssetAs<Material>(Manager.GetHandle("a.ehmaterial"));
    REQUIRE(material);
    CHECK(material->GetOwner() == (key.empty() ? "Ray" : "Other"));
    REQUIRE(SaveMaterial(material, file));
    CHECK((Text(file).find("Renderer: Other") != std::string::npos) == !key.empty());
    CHECK((Text(file).find("Renderer") != std::string::npos) == !key.empty());
}

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: another renderer's material is withheld, untouched, and logged once") {
    const std::string text = "Material:\n  Template: Look.ehmaterialtype\n";   // no key: Ray's
    const auto file = Write("legacy.ehmaterial", text);

    Scene scene;
    std::vector<Entity> entities;
    for (int i = 0; i < 2; ++i) {
        entities.push_back(scene.AddEntity("e"));
        entities.back().AddComponent<MaterialComponent>().MaterialSource = "legacy.ehmaterial";
    }

    const uint64_t before = LogBuffer::Get().LatestSeq();
    ResolveSceneAssets(scene);
    for (auto& e : entities) {
        CHECK_FALSE(e.GetComponent<MaterialComponent>().RuntimeMaterial);
        CHECK(e.GetComponent<MaterialComponent>().ForeignRenderer == "Ray");
    }

    // A reload re-resolves; the key decides both ways.
    const UUID handle = entities[0].GetComponent<MaterialComponent>().MaterialHandle;
    REQUIRE(Manager.ReloadAsset(handle));
    ResolveSceneAssets(scene);
    CHECK(Text(file) == text);
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "does not use it") == 1);
#endif
    Write("legacy.ehmaterial", text + "  Renderer: MaterialTestRenderer\n");
    REQUIRE(Manager.ReloadAsset(handle));
    ResolveSceneAssets(scene);
    CHECK(entities[1].GetComponent<MaterialComponent>().RuntimeMaterial);
    CHECK(entities[1].GetComponent<MaterialComponent>().ForeignRenderer.empty());

    Write("legacy.ehmaterial", text);
    REQUIRE(Manager.ReloadAsset(handle));
    ResolveSceneAssets(scene);
    CHECK_FALSE(entities[1].GetComponent<MaterialComponent>().RuntimeMaterial);
}

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: a bare template name is the renderer's file first, then the project's") {
    Write("Look.ehmaterialtype", kTemplate + "project\n");
    Write("Own.ehmaterialtype", kTemplate + "own\n");
    auto shader = [&](const std::string& source) {
        auto t = Manager.GetAssetAs<MaterialTemplate>(Manager.GetHandle(source));
        return t ? t->ShaderSource : "";
    };
    CHECK(shader("Look.ehmaterialtype") == "renderer");
    CHECK(shader("Own.ehmaterialtype") == "own");
}

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: the default material is the selected renderer's, or nothing") {
    CHECK_FALSE(AssetManager::LoadDefaultMaterial());

    fs::create_directories(Mine.Folder() / "Templates");
    std::ofstream(Mine.Folder() / "Templates" / "DefaultMaterial.ehmaterial")
        << "Material:\n  Template: Look.ehmaterialtype\n";
    auto material = AssetManager::LoadDefaultMaterial();
    REQUIRE(material);
    CHECK(material->RendererName == "MaterialTestRenderer");
    CHECK(material->IsForSelectedRenderer());
    CHECK(AssetManager::LoadDefaultMaterial() != material);   // edits to one must not reach new files

    Renderer::Get().Select("MissingTestRenderer");
    CHECK_FALSE(AssetManager::LoadDefaultMaterial());
}

#ifndef ECHELON_DIST
TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: a template that cannot be found is reported once, not on every call") {
    Write("a.ehmaterial", "Material:\n  Template: Look.ehmaterialtype\n");
    auto material = Manager.GetAssetAs<Material>(Manager.GetHandle("a.ehmaterial"));
    REQUIRE(material);
    Renderer::Get().Select("MissingTestRenderer");

    const uint64_t before = LogBuffer::Get().LatestSeq();
    CHECK_FALSE(material->GetTemplate());
    CHECK_FALSE(material->GetTemplate());
    CHECK(CountLogs(before, "Source not found") == 1);
}
#endif

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: a template created after the first lookup is found") {
    Write("a.ehmaterial", "Material:\n  Template: Late.ehmaterialtype\n");
    auto material = Manager.GetAssetAs<Material>(Manager.GetHandle("a.ehmaterial"));
    REQUIRE(material);
    CHECK_FALSE(material->GetTemplate());
    Write("Late.ehmaterialtype", kTemplate + "late\n");
    CHECK(material->GetTemplate());
}

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: the Renderer value that is empty, or cannot be read") {
    auto load = [&](const std::string& name, const std::string& value) {
        Write(name, "Material:\n  Renderer:" + value + "\n  Template: Look.ehmaterialtype\n");
        return Manager.GetAssetAs<Material>(Manager.GetHandle(name));
    };
    CHECK(load("empty.ehmaterial", "")->GetOwner() == "Ray");
    CHECK(load("tilde.ehmaterial", " ~")->GetOwner() == "Ray");
    for (const char* value : { " [MaterialTestRenderer]", " {a: b}" }) {
        const std::string name = std::string(1, value[1]) + ".ehmaterial";
        auto material = load(name, value);
        const auto file = Dir.Path() / "Project" / "Assets" / name;
        const std::string before = Text(file);
        CHECK_FALSE(material->IsForSelectedRenderer());
        CHECK_FALSE(SaveMaterial(material, file));
        CHECK(Text(file) == before);
    }
}

TEST_CASE_FIXTURE(Fixture, "MaterialRenderer: another renderer's material stays withheld when the selected one is not installed") {
    Write("a.ehmaterial", "Material:\n  Renderer: Other\n  Template: Look.ehmaterialtype\n");
    auto material = Manager.GetAssetAs<Material>(Manager.GetHandle("a.ehmaterial"));
    REQUIRE(material);
    Renderer::Get().Select("MissingTestRenderer");
    CHECK_FALSE(material->IsForSelectedRenderer());
}
