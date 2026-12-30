#include <doctest.h>

#include "TempDir.hpp"
#include "TempRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/AssetMetadata.hpp"
#include "Echelon/Asset/Importers/Importer.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Echelon/Asset/Importers/Scene/SceneImporter.hpp"
#include "Echelon/Asset/Importers/Texture/TextureImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Echelon/Asset/Texture/TextureAsset.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Scene/Scene.hpp"

#include <chrono>
#include <new>
#include <sstream>

using namespace Echelon;

namespace {

    /** @brief Runs out of memory on every file. */
    class ThrowingImporter : public AssetImporter {
    public:
        std::vector<std::string> GetSupportedExtensions() const override { return { ".throws" }; }
        AssetType GetAssetType() const override { return AssetType::Mesh; }
        ImportResult Import(const ImportContext&) override { throw std::bad_alloc(); }
    };

    /** @brief An active project in a temp folder. AssetManager::Init() needs an application, so
     *  only the importers are registered. */
    struct TestProject {
        TempDir      Dir;
        fs::path     Root   = Dir.Path() / "Project";
        fs::path     Assets = Root / "Assets";
        Ref<Project> Previous = Project::GetActive();
        AssetManager& Manager = AssetManager::Get();

        TestProject() {
            Manager.RegisterImporter(CreateRef<TextureImporter>());
            Manager.RegisterImporter(CreateRef<SceneImporter>());
            Manager.RegisterImporter(CreateRef<MaterialImporter>());
            Manager.RegisterImporter(CreateRef<ThrowingImporter>());
            Project::Create(Root, "Project");
        }
        ~TestProject() { Project::SetActive(Previous); }

        fs::path Write(const std::string& name, const std::string& text) const {
            return Dir.Write("Project/Assets/" + name, text);
        }
        fs::path WriteMaterial(const std::string& name, const std::string& shape = "a") const {
            return Write(name, "Material:\n  Template: " + shape + "\n");
        }
        std::string TemplateOf(const UUID& handle) const {
            auto material = Manager.GetAssetAs<Material>(handle);
            return material ? material->TemplateSource : "";
        }
    };

    fs::path MetaOf(fs::path asset) { asset += ".meta"; return asset; }

    std::string ReadFile(const fs::path& file) {
        std::ostringstream out;
        out << std::ifstream(file, std::ios::binary).rdbuf();
        return out.str();
    }

    std::string MetaText(const UUID& handle) { return "Handle: " + handle.ToString() + "\nType: Material\n"; }

    UUID HandleOnDisk(const fs::path& asset) {
        auto meta = LoadMeta(MetaOf(asset));
        return meta ? meta->Handle : UUID::Null();
    }

    int CountLogs(uint64_t since, const std::string& text) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(since, entries);
        int count = 0;
        for (const auto& e : entries) count += e.Message.find(text) != std::string::npos;
        return count;
    }

    /** @brief Uncompressed 24-bit TGA; pass data = false for a header that only claims a size. */
    std::string Tga(int width, int height, bool data) {
        std::string s(18, '\0');
        s[2]  = 2;
        s[12] = static_cast<char>(width & 0xff);  s[13] = static_cast<char>(width >> 8);
        s[14] = static_cast<char>(height & 0xff); s[15] = static_cast<char>(height >> 8);
        s[16] = 24;
        if (data) s.append(static_cast<size_t>(width) * height * 3, '\x7f');
        return s;
    }

    RenderPipelineDesc ImportPipeline(const std::string& text) {
        TempDir dir;
        auto asset = RenderPipelineImporter().Import(ImportContext(dir.Write("p.ehpipeline", text)))
                         .GetAs<RenderPipelineAsset>();
        REQUIRE(asset);
        return asset->GetDescription();
    }

} // namespace

// ---- Handles (.meta) -------------------------------------------------------

TEST_CASE("AssetSafety: an asset copied with its .meta gets its own handle") {
    TestProject p;
    // Both orders, so neither names nor directory order can pass this by luck.
    std::string original, copy;
    SUBCASE("original sorts first") { original = "A.ehmaterial"; copy = "B.ehmaterial"; }
    SUBCASE("copy sorts first")     { original = "B.ehmaterial"; copy = "A.ehmaterial"; }

    const UUID handle;
    const auto originalPath = p.WriteMaterial(original, "original");
    const auto copyPath     = p.WriteMaterial(copy, "copy");
    p.Write(original + ".meta", MetaText(handle));
    p.Write(copy + ".meta", MetaText(handle));
    fs::last_write_time(MetaOf(originalPath), fs::last_write_time(MetaOf(copyPath)) - std::chrono::hours(1));

    p.Manager.RefreshRegistry(p.Assets);
    const UUID a = p.Manager.GetHandle(original);
    const UUID b = p.Manager.GetHandle(copy);
    CHECK(a == handle);
    CHECK(b != handle);
    CHECK_FALSE(b.IsNull());
    CHECK(p.TemplateOf(a) == "original");
    CHECK(p.TemplateOf(b) == "copy");
    CHECK(HandleOnDisk(originalPath) == handle);
    CHECK(HandleOnDisk(copyPath) == b);
}

TEST_CASE("AssetSafety: only looking at an asset writes no .meta, using it later does") {
    TestProject p;
    const auto file = p.WriteMaterial("New.ehmaterial", "seen");
    UUID handle;
    {
        const AssetManager::LookOnly lookOnly;
        handle = p.Manager.GetHandle("New.ehmaterial");
        CHECK(p.TemplateOf(handle) == "seen");
        CHECK(p.Manager.GetHandle("New.ehmaterial") == handle);
    }
    CHECK_FALSE(fs::exists(MetaOf(file)));
    CHECK(p.Manager.GetHandle("New.ehmaterial") == handle);
    REQUIRE(fs::exists(MetaOf(file)));
    CHECK(HandleOnDisk(file) == handle);
}

TEST_CASE("AssetSafety: a texture loaded only to look at it is unloaded again") {
    TestProject p;
    const std::string dot("P6 1 1 255\n\x01\x02\x03", 14);
    p.Write("Seen.png", dot);   // stb goes by the content
    p.Write("Used.png", dot);
    const Ref<Asset> used = p.Manager.GetAsset(p.Manager.GetHandle("Used.png"));
    std::weak_ptr<Asset> seen;
    {
        const AssetManager::LookOnly lookOnly;
        seen = p.Manager.GetAsset(p.Manager.GetHandle("Seen.png"));
        p.Manager.GetAsset(p.Manager.GetHandle("Used.png"));
    }
    CHECK_FALSE(seen.expired());
    p.Manager.ReleaseLookedAt();
    CHECK(seen.expired());
    CHECK(p.Manager.GetAsset(p.Manager.GetHandle("Used.png")) == used);
    CHECK(p.Manager.GetAsset(p.Manager.GetHandle("Seen.png")));
}

TEST_CASE("AssetSafety: with equally old .meta files the shorter path keeps the handle") {
    TestProject p;
    const UUID handle;
    const auto original = p.WriteMaterial("Gold.ehmaterial");
    const auto copy     = p.WriteMaterial("Gold (copy).ehmaterial");
    p.Write("Gold.ehmaterial.meta", MetaText(handle));
    p.Write("Gold (copy).ehmaterial.meta", MetaText(handle));
    fs::last_write_time(MetaOf(copy), fs::last_write_time(MetaOf(original)));

    p.Manager.RefreshRegistry(p.Assets);
    CHECK(p.Manager.GetHandle("Gold.ehmaterial") == handle);
    CHECK(p.Manager.GetHandle("Gold (copy).ehmaterial") != handle);
}

TEST_CASE("AssetSafety: a moved asset keeps its handle, a new file at the old path gets another") {
    TestProject p;
    const auto oldPath = p.WriteMaterial("Old.ehmaterial", "moved");
    const UUID handle  = p.Manager.GetHandle("Old.ehmaterial");
    REQUIRE_FALSE(handle.IsNull());
    REQUIRE(p.TemplateOf(handle) == "moved");

    const auto newPath = p.Assets / "Sub" / "New.ehmaterial";
    fs::create_directories(newPath.parent_path());
    fs::rename(oldPath, newPath);
    fs::rename(MetaOf(oldPath), MetaOf(newPath));

    SUBCASE("before anything uses the old path") {}
    SUBCASE("after a new file took the old path") { p.WriteMaterial("Old.ehmaterial", "new"); }

    CHECK(p.Manager.GetHandle("Sub/New.ehmaterial") == handle);
    CHECK(p.TemplateOf(handle) == "moved");
    CHECK(HandleOnDisk(newPath) == handle);

    p.WriteMaterial("Old.ehmaterial", "new");
    const UUID other = p.Manager.GetHandle("Old.ehmaterial");
    CHECK(other != handle);
    CHECK(p.TemplateOf(other) == "new");
}

TEST_CASE("AssetSafety: a .meta cannot take over a built-in asset's handle") {
    TestProject p;
    const UUID builtin = p.Manager.RegisterPrimitive("AssetSafetyPrimitive", AssetType::Material, [] {
        auto material = CreateRef<Material>();
        material->TemplateSource = "builtin";
        return material;
    });
    p.WriteMaterial("Fake.ehmaterial", "file");
    p.Write("Fake.ehmaterial.meta", MetaText(builtin));

    const UUID handle = p.Manager.GetHandle("Fake.ehmaterial");
    CHECK(handle != builtin);
    CHECK(p.TemplateOf(handle) == "file");
    CHECK(p.TemplateOf(builtin) == "builtin");
}

TEST_CASE("AssetSafety: a damaged .meta is replaced, with a warning") {
    TestProject p;
    std::string text;
    SUBCASE("empty")      { text = ""; }
    SUBCASE("bad handle") { text = "Handle: not-a-uuid\nType: Material\n"; }
    SUBCASE("nil handle") { text = MetaText(UUID::Null()); }
    SUBCASE("not YAML")   { text = "Handle: [unclosed\n<<<<<<< HEAD\n"; }
    SUBCASE("not a map")  { text = "just text"; }

    const auto asset = p.WriteMaterial("M.ehmaterial", "m");
    p.Write("M.ehmaterial.meta", text);
    const uint64_t before = LogBuffer::Get().LatestSeq();

    const UUID handle = p.Manager.GetHandle("M.ehmaterial");
    CHECK_FALSE(handle.IsNull());
    CHECK(p.TemplateOf(handle) == "m");
    CHECK(HandleOnDisk(asset) == handle);
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "eta file '") == 1);
#endif
}

TEST_CASE("AssetSafety: valid .meta files are left alone, also with a relative project path") {
    TestProject p;
    p.WriteMaterial("M.ehmaterial");
    const UUID handle;
    const std::string text = MetaText(handle) + "# untouched\n";
    const auto meta = p.Write("M.ehmaterial.meta", text);

    // The registry scan sees "../../x/Assets", a scene's source path resolves separately.
    std::error_code ec;
    const fs::path relative = fs::relative(p.Root, ec);
    REQUIRE_FALSE(relative.empty());
    REQUIRE(Project::Load(relative / "Project.ehproj"));

    CHECK(p.Manager.GetHandle("M.ehmaterial") == handle);
    CHECK(p.Manager.GetHandle((p.Assets / "M.ehmaterial").string()) == handle);
    CHECK(p.Manager.GetHandle("../Assets/./M.ehmaterial") == handle);
    CHECK(ReadFile(meta) == text);
}

// ---- Paths -----------------------------------------------------------------

TEST_CASE("AssetSafety: paths outside the project are refused and get no .meta") {
    TestProject p;
    const auto outside = p.Dir.Write("Outside.ehmaterial", "Material:\n  Template: x\n");
    const auto sibling = p.Dir.Write("Project/Assets2/S.ehmaterial", "Material:\n  Template: x\n");
    const auto inRoot  = p.Dir.Write("Project/R.ehmaterial", "Material:\n  Template: x\n");
    const auto scene   = p.Dir.Write("Outside.ehscene", "Scene: x\nEntities: []\n");

    for (const std::string& source : {
             std::string("../../Outside.ehmaterial"), outside.string(),
             std::string("../Assets2/S.ehmaterial"), std::string("../R.ehmaterial"),
             std::string("shader:") + outside.string(), scene.string() }) {
        CAPTURE(source);
        CHECK(p.Manager.GetHandle(source).IsNull());
    }
    for (const auto& file : { outside, sibling, inRoot, scene })
        CHECK_FALSE(fs::exists(MetaOf(file)));
}

TEST_CASE("AssetSafety: \"shader:\" reaches the selected renderer's Shaders folder and nothing else") {
    TestProject  p;
    TempRenderer mine("SafetyTestRenderer");
    TempRenderer other("OtherTestRenderer");
    const std::string text = "Material:\n  Template: x\n";
    std::ofstream(mine.Folder() / "Shaders" / "In.ehmaterial") << text;
    std::ofstream(mine.Folder() / "Out.ehmaterial") << text;
    std::ofstream(other.Folder() / "Shaders" / "Other.ehmaterial") << text;

    const auto outside = p.Dir.Write("Outside.ehmaterial", text);

    Renderer::Get().Select("SafetyTestRenderer");
    CHECK_FALSE(p.Manager.GetHandle("shader:In.ehmaterial").IsNull());
    for (const std::string& source : {
             std::string("shader:../Out.ehmaterial"),
             std::string("shader:../../OtherTestRenderer/Shaders/Other.ehmaterial"),
             (other.Folder() / "Shaders" / "Other.ehmaterial").string(),
             // An absolute path after the prefix replaces the folder, so only containment refuses it.
             "shader:" + outside.string(),
             "shader:" + (other.Folder() / "Shaders" / "Other.ehmaterial").string(),
             std::string("shader:"), std::string("shader:Missing.ehmaterial") }) {
        CAPTURE(source);
        CHECK(p.Manager.GetHandle(source).IsNull());
    }
    for (const auto& file : { outside, mine.Folder() / "Out.ehmaterial", other.Folder() / "Shaders" / "Other.ehmaterial" })
        CHECK_FALSE(fs::exists(MetaOf(file)));
#ifndef ECHELON_PLATFORM_WINDOWS
    fs::create_symlink(mine.Folder() / "Out.ehmaterial", mine.Folder() / "Shaders" / "Link.ehmaterial");
    CHECK(p.Manager.GetHandle("shader:Link.ehmaterial").IsNull());
#endif
    Renderer::Get().Shutdown();
}

TEST_CASE("AssetSafety: with no renderer installed, nothing in the working directory counts as its shaders") {
    TestProject p;
    p.Dir.Write("Shaders/Cwd.ehmaterial", "Material:\n  Template: x\n");
    struct Restore { fs::path Cwd = fs::current_path(); ~Restore() { fs::current_path(Cwd); } } restore;
    fs::current_path(p.Dir.Path());

    Renderer::Get().Select("MissingTestRenderer");
    CHECK(p.Manager.GetHandle("shader:Cwd.ehmaterial").IsNull());
    CHECK(p.Manager.GetHandle((p.Dir.Path() / "Shaders" / "Cwd.ehmaterial").string()).IsNull());
    CHECK_FALSE(fs::exists(MetaOf(p.Dir.Path() / "Shaders" / "Cwd.ehmaterial")));
    Renderer::Get().Shutdown();
}

TEST_CASE("AssetSafety: folders, unknown file types and missing files get no .meta") {
    TestProject p;
    p.WriteMaterial("Meshes/M.ehmaterial");
    p.Write("notes.txt", "x");
    fs::create_directories(p.Assets / "Folder.ehmaterial");

    for (const char* source : { "Meshes", "notes.txt", "Folder.ehmaterial", "Missing.ehmaterial", ".", "shader:",
                                "shader:Missing.ehmaterial" }) {
        CAPTURE(source);
        CHECK(p.Manager.GetHandle(source).IsNull());
    }
    for (const char* name : { "Meshes", "notes.txt", "Folder.ehmaterial", "Missing.ehmaterial" })
        CHECK_FALSE(fs::exists(MetaOf(p.Assets / name)));
}

#ifndef ECHELON_PLATFORM_WINDOWS   // creating symlinks needs extra rights there
TEST_CASE("AssetSafety: symlinks cannot lead out of the project") {
    TestProject p;
    const auto outside = p.Dir.Write("Outside.ehmaterial", "Material:\n  Template: x\n");
    p.WriteMaterial("M.ehmaterial", "m");

    SUBCASE("asset") {
        fs::create_symlink(outside, p.Assets / "Link.ehmaterial");
        const UUID handle;
        p.Write("Link.ehmaterial.meta", MetaText(handle));   // also reachable through the registry scan
        p.Manager.RefreshRegistry(p.Assets);
        CHECK(p.Manager.GetHandle("Link.ehmaterial").IsNull());
        CHECK_FALSE(p.Manager.GetAsset(handle));
    }
    SUBCASE("folder") {
        fs::create_directory_symlink(p.Dir.Path(), p.Assets / "Link");
        CHECK(p.Manager.GetHandle("Link/Outside.ehmaterial").IsNull());
    }
    SUBCASE("the Assets folder itself") {
        fs::remove_all(p.Assets);
        fs::create_directory_symlink(p.Dir.Path(), p.Assets);
        CHECK(p.Manager.GetHandle("Outside.ehmaterial").IsNull());
    }
    SUBCASE(".meta to an existing file") {
        const auto victim = p.Dir.Write("victim.txt", "keep me");
        fs::create_symlink(victim, MetaOf(p.Assets / "M.ehmaterial"));
        CHECK(p.TemplateOf(p.Manager.GetHandle("M.ehmaterial")) == "m");
        CHECK(ReadFile(victim) == "keep me");
    }
    SUBCASE(".meta to a missing file") {
        fs::create_symlink(p.Dir.Path() / "created.txt", MetaOf(p.Assets / "M.ehmaterial"));
        CHECK(p.TemplateOf(p.Manager.GetHandle("M.ehmaterial")) == "m");
        CHECK_FALSE(fs::exists(p.Dir.Path() / "created.txt"));
    }
    CHECK_FALSE(fs::exists(MetaOf(outside)));
}
#endif

TEST_CASE("AssetSafety: scenes in Scenes/ still open, by name, legacy path and absolute path") {
    TestProject p;
    auto project = Project::GetActive();
    CHECK(project->OpenScene("Default.ehscene"));
    CHECK(project->OpenScene("Scenes/Default.ehscene"));
    CHECK(project->OpenScene(p.Root / "Scenes" / "Default.ehscene"));
}

// ---- Importers -------------------------------------------------------------

TEST_CASE("AssetSafety: an importer that throws is a failed load") {
    TestProject p;
    p.Write("Bad.throws", "x");
    const UUID handle = p.Manager.GetHandle("Bad.throws");
    REQUIRE_FALSE(handle.IsNull());
    Ref<Asset> asset;
    CHECK_NOTHROW(asset = p.Manager.GetAsset(handle));
    CHECK_FALSE(asset);
    CHECK_NOTHROW(p.Manager.ReloadAsset(handle));
}

TEST_CASE("AssetSafety: oversized images are refused before decoding") {
    TempDir dir;
    TextureImporter importer;
    auto import = [&](const std::string& name, const std::string& data) {
        return importer.Import(ImportContext(dir.Write(name, data)));
    };
    const std::string tooLarge = "image too large";

    CHECK(import("side.tga", Tga(16385, 1, true)).GetMessage().find(tooLarge) == 0);
    CHECK(import("pixels.tga", Tga(16384, 16384, false)).GetMessage().find(tooLarge) == 0);
    CHECK(import("big.hdr", "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 8192 +X 8192\n").GetMessage().find(tooLarge) == 0);

    CHECK(import("wide.tga", Tga(16384, 1, true)).IsSuccess());
    auto small = import("small.tga", Tga(3, 2, true)).GetAs<TextureAsset>();
    REQUIRE(small);
    CHECK(small->GetWidth() == 3);
    CHECK(small->GetHeight() == 2);

    const auto damaged = import("damaged.png", "not an image");
    CHECK_FALSE(damaged.IsSuccess());
    CHECK(damaged.GetMessage().find("stb_image: ") == 0);
}

TEST_CASE("AssetSafety: pipeline numbers are moved into range") {
    const uint64_t before = LogBuffer::Get().LatestSeq();
    const auto d = ImportPipeline(R"(RenderPipeline:
  resources:
    - { name: huge, size: fixed, width: 4000000000, height: 99999999999999999999 }
    - { name: negative, size: fixed, width: -5, height: 0 }
    - { name: inf, scale: .inf }
    - { name: nan, scale: .nan }
    - { name: big, scale: 1.0e+30 }
    - { name: below, scale: -1 }
  passes:
    - name: p
      type: compute
      samples: 4000000000
      inputs:
        - { resource: huge, binding: 4000000000 }
        - { resource: inf, binding: -1 }
      groups: [4000000000, -1, .nan]
)");
    REQUIRE(d.Resources.size() == 6);
    CHECK(d.Resources[0].Width == 16384);
    CHECK(d.Resources[0].Height == 16384);
    CHECK(d.Resources[1].Width == 1);
    CHECK(d.Resources[1].Height == 1);
    CHECK(d.Resources[2].Scale == 4.0f);
    CHECK(d.Resources[3].Scale == 0.0f);
    CHECK(d.Resources[4].Scale == 4.0f);
    CHECK(d.Resources[5].Scale == 0.0f);
    REQUIRE(d.Passes.size() == 1);
    CHECK(d.Passes[0].Samples == 64);
    CHECK(d.Passes[0].Inputs[0].Binding == 79);
    CHECK(d.Passes[0].Inputs[1].Binding == 0);
    CHECK(d.Passes[0].GroupCountX == 65535);
    CHECK(d.Passes[0].GroupCountY == 0);
    CHECK(d.Passes[0].GroupCountZ == 0);
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "is out of range") == 14);
#endif
}

TEST_CASE("AssetSafety: valid pipeline numbers and defaults are unchanged") {
    const uint64_t before = LogBuffer::Get().LatestSeq();
    const auto d = ImportPipeline(R"(RenderPipeline:
  resources:
    - { name: half, scale: 0.5 }
    - { name: full }
    - { name: fixed, size: fixed, width: 640, height: 0x168 }
  passes:
    - { name: a, samples: 4 }
    - { name: b, type: compute, inputs: [{ resource: half, binding: 3 }, { resource: full }], groups: [80, 45, 0] }
)");
    CHECK(d.Resources[0].Scale == 0.5f);
    CHECK(d.Resources[1].Scale == 1.0f);
    CHECK(d.Resources[2].Width == 640);
    CHECK(d.Resources[2].Height == 360);
    CHECK(d.Passes[0].Samples == 4);
    CHECK(d.Passes[1].Samples == 1);
    CHECK(d.Passes[1].Inputs[0].Binding == 3);
    CHECK(d.Passes[1].Inputs[1].Binding == 0);
    CHECK(d.Passes[1].GroupCountX == 80);
    CHECK(d.Passes[1].GroupCountY == 45);
    CHECK(d.Passes[1].GroupCountZ == 0);
    CHECK(CountLogs(before, "is out of range") == 0);

    for (const char* name : { "Basic", "HDR", "None" }) {
        const fs::path file = fs::path(ECHELON_REPO_DIR) / "Renderers/Ray/Templates/Pipelines" / (std::string(name) + ".ehpipeline");
        CHECK(RenderPipelineImporter().Import(ImportContext(file)).IsSuccess());
    }
    CHECK(CountLogs(before, "is out of range") == 0);
}
