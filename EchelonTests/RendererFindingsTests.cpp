// REL-17: renderer audit findings. All on the GPU:
//   ECHELON_GPU_TESTS=1 EchelonTests -tc="RendererFindings*"
#include <doctest.h>

#include "TempDir.hpp"
#include "TempRenderer.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Echelon/Asset/Importers/Shader/ShaderImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/ECS/Entity.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Platform/Window.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "Echelon/Scene/Scene.hpp"
#include "RendererBase/BaseRenderer.hpp"
#include "RendererBase/MaterialCache.hpp"
#include "RendererBase/RenderPassGraph.hpp"

#include <glad/gl.h>

#include <cmath>
#include <cstdlib>

using namespace Echelon;

namespace {

    /** @brief A temp project, a stand-in renderer with the real base shaders, and a GL device. */
    struct Fixture {
        TempDir       Dir;
        TempRenderer  Mine{ "FindingsTestRenderer" };
        Ref<Project>  Previous = Project::GetActive();
        AssetManager& Manager  = AssetManager::Get();
        Scope<Window> Screen   = Window::Create();

        Fixture() {
            REQUIRE(Screen);
            REQUIRE(GraphicsAPI::Init());
            Manager.Shutdown();
            Manager.RegisterImporter(CreateRef<ShaderImporter>());
            Manager.RegisterImporter(CreateRef<MaterialTemplateImporter>());
            Manager.RegisterImporter(CreateRef<RenderPipelineImporter>());
            Project::Create(Dir.Path() / "Project", "Project");
            for (const auto& file : fs::directory_iterator(fs::path(ECHELON_REPO_DIR) / "RendererBase/Shaders"))
                fs::copy_file(file.path(), Mine.Folder() / "Shaders" / file.path().filename());
            Renderer::Get().Select("FindingsTestRenderer");
        }
        ~Fixture() {
            Manager.Shutdown();
            Renderer::Get().Shutdown();
            GraphicsAPI::Shutdown();
            Project::SetActive(Previous);
        }
        fs::path Write(const std::string& name, const std::string& text) const {
            return Dir.Write("Project/Assets/" + name, text);
        }
    };

    int CountLogs(uint64_t since, const std::string& text) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(since, entries);
        int count = 0;
        for (const auto& e : entries) count += e.Level >= LogLevel::Warn && e.Message.find(text) != std::string::npos;
        return count;
    }

    struct Probe : BaseRenderer {
        Probe() : BaseRenderer("Probe") {}
        RendererInfo GetInfo() const override { RendererInfo info{}; info.Name = "Probe"; return info; }
        using BaseRenderer::m_SceneLights;
    };

    Ref<Texture> Target(uint32_t size) {
        TextureDesc td;
        td.Type  = TextureType::RenderTarget;
        td.Usage = TextureUsage::RenderTarget | TextureUsage::Sampled;
        td.Width = td.Height = size;
        return GraphicsAPI::GetDevice()->CreateTexture(td);
    }

    const bool kNoGpu = !std::getenv("ECHELON_GPU_TESTS");

} // namespace

TEST_CASE_FIXTURE(Fixture, "RendererFindings: lights, a zero-scale parent and a pipeline without 'forward' on the GPU"
                  * doctest::skip(kNoGpu)) {
    Write("Pipelines/Forward.ehpipeline",
          "RenderPipeline:\n  resources: []\n  passes:\n    - name: main\n      type: graphics\n"
          "      color:\n        - { resource: \"$backbuffer\", load: clear, store: store }\n");

    auto scene  = CreateRef<Scene>("Test");
    Entity flat = scene->AddEntity("Flat");
    flat.GetComponent<TransformComponent>().Scale = glm::vec3(0.0f);
    for (int i = 0; i < 16; ++i) scene->AddEntity("Light").AddComponent<LightComponent>();   // the view is newest first: the child is kept
    Entity child = scene->AddEntity("Light");
    child.AddComponent<LightComponent>();
    REQUIRE(scene->SetParent(child, flat));

    const uint64_t before = LogBuffer::Get().LatestSeq();
    Probe renderer;
    REQUIRE(renderer.Init(GraphicsAPI::GetDevice()));
    const auto output = Target(16);
    for (int i = 0; i < 3; ++i) renderer.Render(scene, {}, output);

    REQUIRE(renderer.m_SceneLights.size() == 16);
    for (const auto& light : renderer.m_SceneLights)
        CHECK(std::isfinite(light.Direction.x + light.Direction.y + light.Direction.z));
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "17 lights are enabled; only 16 are used") == 1);
    CHECK(CountLogs(before, "has no pass named 'forward'") == 1);
#endif
}

TEST_CASE_FIXTURE(Fixture, "RendererFindings: an over-long shader name does not throw out of Render on the GPU"
                  * doctest::skip(kNoGpu)) {
    Write("Pipelines/Forward.ehpipeline",
          "RenderPipeline:\n  resources: []\n  passes:\n    - name: post\n      type: fullscreen\n"
          "      shader: " + std::string(400, 'a') + ".slang\n"
          "      color:\n        - { resource: \"$backbuffer\", load: clear, store: store }\n");
    Probe renderer;
    const auto scene  = CreateRef<Scene>("Test");
    const auto output = Target(16);
    CHECK_NOTHROW(renderer.Init(GraphicsAPI::GetDevice()));
    CHECK_NOTHROW(renderer.Render(scene, {}, output));
}

TEST_CASE_FIXTURE(Fixture, "RendererFindings: a compute pass writing the backbuffer is refused on the GPU"
                  * doctest::skip(kNoGpu)) {
    RenderPipelineDesc desc;
    PassDesc pass;
    pass.Name = "writes";
    pass.Type = PassType::Compute;
    PassInput out;
    out.Resource       = "$backbuffer";
    out.AsStorageImage = true;
    pass.Inputs.push_back(out);
    desc.Passes.push_back(pass);

    const uint64_t before = LogBuffer::Get().LatestSeq();
    RenderPassGraph graph;
    CHECK_FALSE(graph.CompileFrom(desc, GraphicsAPI::GetDevice()));
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "cannot write the backbuffer") == 1);
#endif
}

TEST_CASE_FIXTURE(Fixture, "RendererFindings: typing a texture path logs one message on the GPU"
                  * doctest::skip(kNoGpu)) {
    Write("S.slang",
          "Sampler2D u_Tex;\n"
          "[shader(\"vertex\")] float4 vertexMain(float3 p : POSITION) : SV_Position { return float4(p, 1); }\n"
          "[shader(\"fragment\")] float4 fragmentMain() : SV_Target { return u_Tex.Sample(float2(0, 0)); }\n");
    Write("Look.ehmaterialtype", "MaterialTemplate:\n  Shader: S.slang\n");
    auto material = CreateRef<Material>();
    material->TemplateSource = "Look.ehmaterialtype";

    const uint64_t before = LogBuffer::Get().LatestSeq();
    MaterialCache cache;
    for (const char* typed : { "t", "te", "tex", "tex.png" }) {
        material->Textures["u_Tex"] = typed;
        ++material->Version;
        cache.GetOrBuild(material, GraphicsAPI::GetDevice(), nullptr, {});
    }
#ifndef ECHELON_DIST
    CHECK(CountLogs(before, "for sampler 'u_Tex'") == 1);
    CHECK(CountLogs(before, "Source not found") == 0);
#endif
}

TEST_CASE_FIXTURE(Fixture, "RendererFindings: DrawToWindow copies each new picture on the GPU"
                  * doctest::skip(kNoGpu)) {
    for (const uint32_t color : { 0xFF0000FFu, 0xFF00FF00u }) {   // RGBA bytes: red, then green
        const auto image = Target(4);
        const std::vector<uint32_t> pixels(16, color);
        image->SetData(pixels.data(), pixels.size() * sizeof(uint32_t));
        GraphicsAPI::Get()->DrawToWindow(image);
        uint32_t shown = 0;
        glReadPixels(1, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &shown);
        CHECK(shown == color);
        CHECK(glGetError() == GL_NO_ERROR);
    }
}
