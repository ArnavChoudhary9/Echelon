#include <doctest.h>

#include "TempDir.hpp"

#include "Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Asset/RenderPipeline/RenderPipelineAsset.hpp"

#include <map>

using namespace Echelon;

namespace {
    // Straight to the importer: AssetManager would write .meta files next to the shipped presets.
    ImportResult Import(const fs::path& file) { return RenderPipelineImporter().Import(ImportContext(file)); }

    const fs::path kPresets = fs::path(ECHELON_REPO_DIR) / "Renderers/Ray/Templates/Pipelines";

    RenderPipelineDesc ImportPreset(const char* name) {
        auto result = Import(kPresets / name);
        REQUIRE(result.IsSuccess());
        auto asset = result.GetAs<RenderPipelineAsset>();
        REQUIRE(asset);
        return asset->GetDescription();
    }
}

TEST_CASE("RenderPipeline: every shipped preset parses with the expected passes") {
    using Passes = std::vector<std::pair<std::string, PassType>>;
    const std::map<std::string, Passes> expected = {
        { "None.ehpipeline",  {} },
        { "Basic.ehpipeline", { { "forward", PassType::Graphics } } },
        { "HDR.ehpipeline",   { { "forward", PassType::Graphics }, { "bloom", PassType::Compute },
                                { "tonemap", PassType::Fullscreen } } },
    };

    size_t found = 0;
    for (const auto& entry : fs::directory_iterator(kPresets)) {
        if (entry.path().extension() != ".ehpipeline") continue;
        const std::string name = entry.path().filename().string();
        CAPTURE(name);
        ++found;
        REQUIRE_MESSAGE(expected.count(name) == 1, "new preset: add its expected passes here");

        Passes passes;
        for (const auto& pass : ImportPreset(name.c_str()).Passes) {
            CHECK(pass.Enabled);
            passes.emplace_back(pass.Name, pass.Type);
        }
        CHECK((passes == expected.at(name)));
    }
    CHECK(found == expected.size());
}

TEST_CASE("RenderPipeline: Basic preset fields") {
    const auto d = ImportPreset("Basic.ehpipeline");
    REQUIRE(d.Resources.size() == 1);
    CHECK(d.Resources[0].Name == "depth");
    CHECK((d.Resources[0].Format == TextureFormat::D32_FLOAT));
    CHECK((d.Resources[0].SizePolicy == ResourceSizePolicy::SwapchainRelative));

    REQUIRE(d.Passes.size() == 1);
    REQUIRE(d.Passes[0].ColorOutputs.size() == 1);
    CHECK(d.Passes[0].ColorOutputs[0].Resource == kBackbufferResource);
    CHECK((d.Passes[0].ColorOutputs[0].Load == LoadOp::Clear));
    REQUIRE(d.Passes[0].DepthOutput.has_value());
    CHECK(d.Passes[0].DepthOutput->Resource == "depth");
    CHECK((d.Passes[0].DepthOutput->Store == StoreOp::DontCare));
}

TEST_CASE("RenderPipeline: HDR preset fields") {
    const auto d = ImportPreset("HDR.ehpipeline");
    REQUIRE(d.Resources.size() == 3);
    CHECK((d.Resources[0].Format == TextureFormat::RGBA16_FLOAT));
    CHECK((d.Resources[2].SizePolicy == ResourceSizePolicy::Fixed));
    CHECK(d.Resources[2].Width == 640);
    CHECK(d.Resources[2].Height == 360);

    REQUIRE(d.Passes.size() == 3);
    CHECK(d.Passes[0].Samples == 4);
    const auto& bloom = d.Passes[1];
    CHECK(bloom.Shader == "Bloom.slang");
    REQUIRE(bloom.Inputs.size() == 2);
    CHECK(bloom.Inputs[0].Resource == "hdr");
    CHECK_FALSE(bloom.Inputs[0].AsStorageImage);
    CHECK(bloom.Inputs[1].Binding == 1);
    CHECK(bloom.Inputs[1].AsStorageImage);
    CHECK(bloom.GroupCountX == 80);
    CHECK(bloom.GroupCountY == 45);
    CHECK(bloom.GroupCountZ == 1);
    CHECK(d.Passes[2].Shader == "Tonemap.slang");
    REQUIRE(d.Passes[2].ColorOutputs.size() == 1);
    CHECK(d.Passes[2].ColorOutputs[0].Resource == kBackbufferResource);
}

TEST_CASE("RenderPipeline: a pipeline with no passes is valid") {
    TempDir dir;
    std::string text;
    SUBCASE("empty lists")     { text = "RenderPipeline:\n  resources: []\n  passes: []\n"; }
    SUBCASE("no passes key")   { text = "RenderPipeline:\n  resources: []\n"; }

    auto result = Import(dir.Write("p.ehpipeline", text));
    REQUIRE(result.IsSuccess());
    auto asset = result.GetAs<RenderPipelineAsset>();
    REQUIRE(asset);
    CHECK(asset->IsValid());
    CHECK(asset->GetDescription().Passes.empty());
}

TEST_CASE("RenderPipeline: a malformed or missing file is a failed import") {
    TempDir dir;
    fs::path file;
    SUBCASE("missing file")      { file = dir.Path() / "nope.ehpipeline"; }
    SUBCASE("YAML syntax error") { file = dir.Write("p.ehpipeline", "RenderPipeline:\n  passes: [ { name: a }"); }
    SUBCASE("not a map")         { file = dir.Write("p.ehpipeline", "just some text"); }
    SUBCASE("pass is not a map") { file = dir.Write("p.ehpipeline", "RenderPipeline: { passes: [forward] }"); }

    ImportResult result;
    REQUIRE_NOTHROW(result = Import(file));
    CHECK_FALSE(result.IsSuccess());
    CHECK_FALSE(result.GetAsset());
    CHECK_FALSE(result.GetMessage().empty());
}
