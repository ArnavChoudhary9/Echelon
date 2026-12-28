#include <doctest.h>

#include "FakeWindow.hpp"
#include "TempRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Mesh/Primitives.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Renderer/VirtualRenderer.hpp"
#include "Echelon/Scene/Scene.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace Echelon;

namespace {

    // Only what every renderer must implement.
    class MinimalRenderer : public RendererAPI {
    public:
        bool         Init(const Ref<Device>&) override { return true; }
        void         Shutdown() override {}
        void         Render(const Ref<Scene>&, const RenderView&, const Ref<Texture>&) override {}
        RendererInfo GetInfo() const override { return {}; }
    };

    class RecordingTexture : public Texture {
    public:
        uint32_t      GetWidth() const override { return 3; }
        uint32_t      GetHeight() const override { return 2; }
        uint32_t      GetDepth() const override { return 1; }
        uint32_t      GetMipLevels() const override { return 1; }
        TextureType   GetType() const override { return TextureType::RenderTarget; }
        TextureFormat GetFormat() const override { return TextureFormat::RGBA8_UNORM; }
        void          SetData(const void* data, uint64_t size, uint32_t, uint32_t) override {
            const auto* bytes = static_cast<const uint8_t*>(data);
            Bytes.assign(bytes, bytes + size);
            ++Uploads;
        }
        std::vector<uint8_t> Bytes;
        int                  Uploads = 0;
    };

    /** @brief Select + Init() without a device; the service is process-wide, so always shut it down. */
    struct RunningRenderer {
        FakeWindow Window;
        explicit RunningRenderer(const std::string& name) {
            Renderer::Get().Select(name);
            Renderer::Get().Init(Window);
        }
        ~RunningRenderer() { Renderer::Get().Shutdown(); }
    };

    /** @brief The virtual renderer runs, and the reason names the renderer and `where` it looked. */
    void CheckVirtual(const std::string& name, const fs::path& where) {
        auto& renderer = Renderer::Get();
        REQUIRE(renderer.GetActive());
        CHECK(dynamic_cast<VirtualRenderer*>(renderer.GetActive()));
        CHECK(renderer.GetProblem().find("'" + name + "'") != std::string::npos);
        CHECK(renderer.GetProblem().find(where.string()) != std::string::npos);
    }

} // namespace

TEST_CASE("RendererAPI: picking is unsupported by default, which is not the same as background") {
    MinimalRenderer renderer;
    CHECK(renderer.Pick(0, 0) == std::nullopt);
    CHECK(renderer.GetStats().DrawCalls == 0);
}

TEST_CASE("Renderer: before Init, every call is harmless") {
    auto& renderer = Renderer::Get();
    renderer.Shutdown();
    CHECK(renderer.GetActive() == nullptr);
    CHECK(renderer.GetProblem().empty());
    CHECK(renderer.GetOutput() == nullptr);
    renderer.OnResize(0, 0);
    renderer.OnResize(64, 64);
    CHECK(renderer.GetOutput() == nullptr);
    renderer.Render(CreateRef<Scene>("Test"), {});
    renderer.Render(nullptr, {});
}

TEST_CASE("Renderer: a renderer that is not installed gives the virtual renderer and a reason") {
    auto& renderer = Renderer::Get();
    {
        RunningRenderer running("MissingTestRenderer");
        CheckVirtual("MissingTestRenderer", RendererLoader::RenderersDir());
        CHECK(renderer->Pick(0, 0) == std::nullopt);   // so a click keeps the selection

        // The Inspector shows what is resolved, whoever draws.
        AssetManager::Get().RegisterPrimitive("RendererTestMesh", AssetType::Mesh,
                                              [] { return MeshPrimitives::CreateCube(); });
        auto scene = CreateRef<Scene>("Test");
        auto& mesh = scene->AddEntity("E").AddComponent<MeshComponent>();
        mesh.MeshSource = "RendererTestMesh";
        renderer.Render(scene, {});
        CHECK(mesh.RuntimeMesh);

        renderer.Shutdown();
        CHECK(renderer.GetActive() == nullptr);
        CHECK(renderer.GetProblem().empty());
        renderer.Render(scene, {});
    }   // shuts down again

    RunningRenderer again("MissingTestRenderer");
    CheckVirtual("MissingTestRenderer", RendererLoader::RenderersDir());
}

TEST_CASE("Renderer: a refused library gives the virtual renderer and the loader's reason") {
    const fs::path engine = RendererLoader::ResolveLibraryPath("Echelon").filename();
    TempRenderer   plugin("RefusedTestRenderer", RendererLoader::ExecutableDir().parent_path() / "Echelon" / engine);

    RunningRenderer running("RefusedTestRenderer");
    CheckVirtual("RefusedTestRenderer", RendererLoader::ResolveLibraryPath("RefusedTestRenderer"));
    CHECK(Renderer::Get().GetProblem().find("missing 'CreateRenderer' export") != std::string::npos);
}

TEST_CASE("Renderer: a plugin whose Init fails gives the virtual renderer") {
    // Ray itself: without a graphics device, as here, its Init returns false.
    const fs::path ray = RendererLoader::ExecutableDir().parent_path() / "Ray" /
                         RendererLoader::ResolveLibraryPath("Ray").filename();
    if (!fs::exists(ray)) { MESSAGE("skipped: Ray is not built"); return; }
    TempRenderer plugin("FailingTestRenderer", ray);

    RunningRenderer running("FailingTestRenderer");
    CheckVirtual("FailingTestRenderer", RendererLoader::ResolveLibraryPath("FailingTestRenderer"));
    CHECK(Renderer::Get().GetProblem().find("initialization failed") != std::string::npos);
}

TEST_CASE("Renderer: installed renderers are the folders that hold their library") {
    const auto installed = [](const std::string& name) {
        const auto names = RendererLoader::InstalledRenderers();
        return std::find(names.begin(), names.end(), name) != names.end();
    };

    TempRenderer good("ScanTestRenderer");
    TempRenderer empty("EmptyTestRenderer");
    fs::remove(RendererLoader::ResolveLibraryPath("EmptyTestRenderer"));
    std::ofstream(RendererLoader::RenderersDir() / "StrayTestFile") << "x";

    CHECK(installed("ScanTestRenderer"));
    CHECK_FALSE(installed("EmptyTestRenderer"));
    CHECK_FALSE(installed("StrayTestFile"));
    fs::remove(RendererLoader::RenderersDir() / "StrayTestFile");

    auto& renderer = Renderer::Get();
    renderer.Select("ScanTestRenderer");
    CHECK(renderer.GetFile("Shaders") == good.Folder() / "Shaders");
    for (const std::string& name : {
             std::string(), std::string("."), std::string(".."), std::string("EmptyTestRenderer"),
             std::string("../Renderers/ScanTestRenderer"), std::string("ScanTestRenderer/"),
             good.Folder().string() }) {
        CAPTURE(name);
        renderer.Select("ScanTestRenderer");
        renderer.Select(name);
        CHECK(renderer.GetFile("Shaders").empty());
    }
    renderer.Shutdown();
}

TEST_CASE("VirtualRenderer: fills the output with the clear colour, once per change") {
    VirtualRenderer renderer;
    REQUIRE(renderer.Init(nullptr));
    const auto scene  = CreateRef<Scene>("Test");
    const auto output = CreateRef<RecordingTexture>();
    RenderView view;
    view.ClearColor = { 1.0f, 0.0f, 0.2f, 1.0f };

    renderer.Render(scene, view, output);
    REQUIRE(output->Bytes.size() == 3 * 2 * 4);
    const std::vector<uint8_t> expected = { 255, 0, 51, 255 };
    for (size_t i = 0; i < output->Bytes.size(); i += 4)
        CHECK(std::equal(expected.begin(), expected.end(), output->Bytes.begin() + i));

    renderer.Render(scene, view, output);
    CHECK(output->Uploads == 1);

    const auto resized = CreateRef<RecordingTexture>();
    renderer.Render(scene, view, resized);
    CHECK(resized->Uploads == 1);

    view.ClearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
    renderer.Render(scene, view, resized);
    CHECK(resized->Uploads == 2);
    CHECK(resized->Bytes[0] == 0);

    renderer.Shutdown();
    CHECK(resized.use_count() == 1);   // GPU memory must not outlive the device
}
