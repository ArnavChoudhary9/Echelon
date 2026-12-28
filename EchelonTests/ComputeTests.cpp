#include <doctest.h>

#include "Echelon/Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Echelon/Asset/Importers/Shader/ShaderImporter.hpp"
#include "Echelon/Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/Compute/ComputeShader.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Platform/Window.hpp"
#include "Echelon/Renderer/RendererService.hpp"
#include "TempDir.hpp"

#include <cstdlib>
#include <map>

using namespace Echelon;

namespace {

    // ---- Shaders ----

    const char* k_Fill = R"(
struct Params { uint base; uint scale; };
[[vk::binding(0, 0)]] ConstantBuffer<Params> u_Params;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> u_Out;

[shader("compute")]
[numthreads(64, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    u_Out[id.x] = u_Params.base + id.x * u_Params.scale;
}
)";

    // Reads the first pass's buffer and writes a texture.
    const char* k_ToTexture = R"(
[[vk::binding(0, 0)]] StructuredBuffer<uint> u_In;
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> u_Image;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    u_Image[id.xy] = float4((u_In[id.y * 8 + id.x] & 255) / 255.0, id.x / 255.0, id.y / 255.0, 1.0);
}
)";

    // Samples that texture back into a buffer.
    const char* k_FromTexture = R"(
[[vk::binding(0, 0)]] Sampler2D u_Source;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> u_Out;

[shader("compute")]
[numthreads(8, 8, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    float4 c = u_Source.SampleLevel((float2(id.xy) + 0.5) / 8.0, 0);
    uint3 v = uint3(round(c.rgb * 255.0));
    u_Out[id.y * 8 + id.x] = v.r | (v.g << 8) | (v.b << 16);
}
)";

    // ---- Fakes: record what the helper asks of the back end ----

    class FakeBuffer : public Buffer {
    public:
        explicit FakeBuffer(BufferUsage usage, uint64_t size = 16) : m_Usage(usage), m_Size(size) {}
        void*       Map() override { return nullptr; }
        void        Unmap() override {}
        void        SetData(const void*, uint64_t, uint64_t) override {}
        uint64_t    GetSize() const override { return m_Size; }
        BufferUsage GetUsage() const override { return m_Usage; }
    private:
        BufferUsage m_Usage;
        uint64_t    m_Size;
    };

    class FakeTexture : public Texture {
    public:
        explicit FakeTexture(TextureType type) : m_Type(type) {}
        uint32_t      GetWidth() const override { return 8; }
        uint32_t      GetHeight() const override { return 8; }
        uint32_t      GetDepth() const override { return 1; }
        uint32_t      GetMipLevels() const override { return 2; }
        TextureType   GetType() const override { return m_Type; }
        TextureFormat GetFormat() const override { return TextureFormat::RGBA8_UNORM; }
        void          SetData(const void*, uint64_t, uint32_t, uint32_t) override {}
    private:
        TextureType m_Type;
    };

    class FakeShader : public Shader {
    public:
        const std::string&      GetName() const override { return m_Name; }
        bool                    HasStage(ShaderStage) const override { return true; }
        const ShaderReflection& GetReflection() const override { return m_Reflection; }
    private:
        std::string      m_Name;
        ShaderReflection m_Reflection;
    };

    struct Recorded {
        std::map<uint32_t, Ref<Buffer>> Buffers;
        int      Dispatches = 0;
        uint32_t Groups[3]  = {};
    };

    class FakeSet : public DescriptorSet {
    public:
        explicit FakeSet(Recorded& r) : m_R(r) {}
        void SetBuffer(uint32_t binding, const Ref<Buffer>& buffer, uint64_t, uint64_t) override { m_R.Buffers[binding] = buffer; }
        void SetTexture(uint32_t, const Ref<Texture>&, const Ref<Sampler>&) override {}
        void Update() override {}
    private:
        Recorded& m_R;
    };

    class FakeCommands : public CommandBuffer {
    public:
        explicit FakeCommands(Recorded& r) : m_R(r) {}
        void Begin() override {}
        void End() override {}
        void BeginRenderPass(const Ref<RenderPass>&, const Ref<Framebuffer>&) override {}
        void EndRenderPass() override {}
        void BindPipeline(const Ref<Pipeline>&) override {}
        void BindComputePipeline(const Ref<ComputePipeline>&) override {}
        void BindVertexBuffer(const Ref<Buffer>&, uint32_t, uint64_t) override {}
        void BindIndexBuffer(const Ref<Buffer>&, IndexType, uint64_t) override {}
        void BindDescriptorSet(const Ref<DescriptorSet>&, uint32_t) override {}
        void Draw(uint32_t, uint32_t, uint32_t, uint32_t) override {}
        void DrawIndexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override {}
        void Dispatch(uint32_t x, uint32_t y, uint32_t z) override {
            ++m_R.Dispatches;
            m_R.Groups[0] = x; m_R.Groups[1] = y; m_R.Groups[2] = z;
        }
        void SetViewport(const Viewport&) override {}
        void SetScissor(const ScissorRect&) override {}
    private:
        Recorded& m_R;
    };

    class FakeDevice : public Device {
    public:
        Recorded R;

        Ref<Shader>          CreateShader(const ShaderDesc&) override { return CreateRef<FakeShader>(); }
        Ref<ComputePipeline> CreateComputePipeline(const ComputePipelineDesc&) override { return CreateRef<ComputePipeline>(); }
        Ref<DescriptorSet>   AllocateDescriptorSet(const Ref<DescriptorSetLayout>&) override { return CreateRef<FakeSet>(R); }
        Ref<CommandBuffer>   CreateCommandBuffer() override { return CreateRef<FakeCommands>(R); }

        Ref<Buffer>              CreateBuffer(const BufferDesc&) override { return nullptr; }
        Ref<Texture>             CreateTexture(const TextureDesc&) override { return nullptr; }
        Ref<Sampler>             CreateSampler(const SamplerDesc&) override { return nullptr; }
        Ref<Pipeline>            CreatePipeline(const PipelineDesc&) override { return nullptr; }
        Ref<RenderPass>          CreateRenderPass(const RenderPassDesc&) override { return nullptr; }
        Ref<Framebuffer>         CreateFramebuffer(const FramebufferDesc&) override { return nullptr; }
        Ref<Swapchain>           CreateSwapchain(const SwapchainDesc&) override { return nullptr; }
        Ref<DescriptorSetLayout> CreateDescriptorSetLayout(const DescriptorSetLayoutDesc&) override { return nullptr; }
        void                     WaitIdle() override {}
    };

} // namespace

TEST_CASE("Compute: binds by name and refuses what it was not given") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    auto fill = ComputeShader::Load(device, dir.Write("Fill.slang", k_Fill));
    REQUIRE(fill);

    const auto uniform = CreateRef<FakeBuffer>(BufferUsage::UniformBuffer);
    const auto storage = CreateRef<FakeBuffer>(BufferUsage::StorageBuffer);

    CHECK_FALSE(fill->Dispatch(1));
    CHECK(fill->GetError().find("'u_Out', 'u_Params'") != std::string::npos);
    CHECK_FALSE(fill->SetBuffer("nope", storage));
    CHECK_FALSE(fill->SetBuffer("u_Params", storage));
    CHECK_FALSE(fill->SetBuffer("u_Out", uniform));
    CHECK_FALSE(fill->SetBuffer("u_Out", nullptr));

    CHECK(fill->SetBuffer("u_Params", uniform));
    CHECK_FALSE(fill->Dispatch(1));
    CHECK(fill->SetBuffer("u_Out", storage));
    CHECK(device->R.Dispatches == 0);
    CHECK(fill->Dispatch(4, 3, 2));
    CHECK(device->R.Dispatches == 1);
    CHECK((device->R.Groups[0] == 4 && device->R.Groups[1] == 3 && device->R.Groups[2] == 2));
    CHECK(device->R.Buffers[0] == uniform);
    CHECK(device->R.Buffers[1] == storage);
}

TEST_CASE("Compute: the Compute renderer's shader binds what the renderer gives it") {
    const auto device = CreateRef<FakeDevice>();
    auto trace = ComputeShader::Load(device, std::filesystem::path(ECHELON_REPO_DIR) / "Renderers/Compute/Shaders/Trace.slang");
    REQUIRE(trace);
    CHECK(trace->SetBuffer("g_Frame", CreateRef<FakeBuffer>(BufferUsage::UniformBuffer, 128)));
    CHECK(trace->SetBuffer("g_Objects", CreateRef<FakeBuffer>(BufferUsage::StorageBuffer)));
    CHECK(trace->SetBuffer("g_Ids", CreateRef<FakeBuffer>(BufferUsage::StorageBuffer)));
    CHECK(trace->SetStorageTexture("g_Output", CreateRef<FakeTexture>(TextureType::Texture2D)));
    CHECK(trace->Dispatch(1));
}

TEST_CASE("Compute: made from an imported asset, a repeated failure is logged once") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    ShaderImporter importer;
    const auto asset = importer.Import(ImportContext(dir.Write("Fill.slang", k_Fill))).GetAs<ShaderAsset>();
    REQUIRE(asset);
    auto fill = ComputeShader::Create(device, *asset, "Fill.slang (pass 'fill')");
    REQUIRE(fill);
    CHECK(fill->NameAt(0) == "u_Params");
    CHECK(fill->NameAt(1) == "u_Out");
    CHECK(fill->NameAt(7).empty());

    const uint64_t logStart = LogBuffer::Get().LatestSeq();
    for (int frame = 0; frame < 3; ++frame)
        CHECK_FALSE(fill->Dispatch(1));
    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(logStart, entries);
#ifndef ECHELON_DIST
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Message.find("pass 'fill'") != std::string::npos);
    CHECK(entries[0].Message.find("'u_Out', 'u_Params'") != std::string::npos);
#endif
}

// The base renderer binds a compute pass's inputs by number and refuses to run with any left over.
TEST_CASE("Compute: the shipped pipelines bind everything their compute passes declare") {
    const std::filesystem::path repo = ECHELON_REPO_DIR;
    const auto device = CreateRef<FakeDevice>();
    int passes = 0;
    for (const char* file : { "Renderers/Ray/Templates/Pipelines/HDR.ehpipeline",
                              "DefaultProject/Assets/Pipelines/Forward.ehpipeline" }) {
        RenderPipelineImporter pipelines;
        const auto pipeline = pipelines.Import(ImportContext(repo / file)).GetAs<RenderPipelineAsset>();
        REQUIRE(pipeline);
        for (const auto& pass : pipeline->GetDescription().Passes) {
            if (pass.Type != PassType::Compute) continue;
            auto path = repo / "Renderers/Ray/Shaders" / pass.Shader;
            if (!std::filesystem::exists(path))
                path = repo / "DefaultProject/Assets" / pass.Shader;
            const auto shader = ComputeShader::Load(device, path);
            REQUIRE(shader);
            for (const auto& in : pass.Inputs) {
                const auto name = shader->NameAt(in.Binding);
                if (in.AsStorageImage)
                    CHECK(shader->SetStorageTexture(name, CreateRef<FakeTexture>(TextureType::Texture2D)));
                else
                    CHECK(shader->SetTexture(name, CreateRef<FakeTexture>(TextureType::Texture2D), CreateRef<Sampler>()));
            }
            CHECK_MESSAGE(shader->Dispatch(1), shader->GetError());
            ++passes;
        }
    }
    CHECK(passes == 3);
}

TEST_CASE("Compute: a shader needing renderer inputs is refused") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    dir.Write("FakeRenderer.slang", R"(
public struct Frame { public float4x4 ViewProjection; };
public ConstantBuffer<Frame> g_Frame;
)");
    auto shader = ComputeShader::Load(device, dir.Write("NeedsFrame.slang", R"(
import FakeRenderer;
RWStructuredBuffer<float4> u_Out;

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain() { u_Out[0] = mul(g_Frame.ViewProjection, float4(1, 1, 1, 1)); }
)"));
    REQUIRE(shader);
    CHECK(shader->SetBuffer("u_Out", CreateRef<FakeBuffer>(BufferUsage::StorageBuffer)));
    CHECK_FALSE(shader->Dispatch(1));
    CHECK(shader->GetError().find("'g_Frame'") != std::string::npos);
    CHECK(shader->GetError().find("renderer inputs") != std::string::npos);
    CHECK(device->R.Dispatches == 0);
}

TEST_CASE("Compute: files that cannot be run are refused at load") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    std::string error;

    CHECK_FALSE(ComputeShader::Load(device, dir.Path() / "Missing.slang", &error));
    CHECK(error.find("Missing.slang") != std::string::npos);

    CHECK_FALSE(ComputeShader::Load(device, dir.Write("NoModule.slang", "import NotHere;\n"), &error));
    CHECK(error.find("renderer must be installed") != std::string::npos);

    // The hint is only for imports; other errors carry the compiler's own message.
    CHECK_FALSE(ComputeShader::Load(device, dir.Write("Typo.slang", "void main() { nothing; }"), &error));
    CHECK(error.find("nothing") != std::string::npos);
    CHECK(error.find("renderer must be installed") == std::string::npos);   // the temp path may say "renderer"

    const auto graphics = dir.Write("Graphics.slang", R"(
[shader("fragment")]
float4 fragmentMain() : SV_Target { return 1; }
)");
    CHECK_FALSE(ComputeShader::Load(device, graphics, &error));
    CHECK(error.find("compute") != std::string::npos);

    CHECK_FALSE(ComputeShader::Load(nullptr, graphics, &error));
}

TEST_CASE("Compute: resources must be bound as their own kind") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    auto shader = ComputeShader::Load(device, dir.Write("Kinds.slang", R"(
struct Big { float4x4 m; };
[[vk::binding(0, 0)]] ConstantBuffer<Big> u_Big;
[[vk::binding(1, 0)]] RWByteAddressBuffer u_Out;
[[vk::binding(2, 0)]] Sampler2D u_Tex;
[[vk::binding(3, 0)]] [[vk::image_format("rgba8")]] RWTexture2D<float4> u_Img;

struct In { uint3 id : SV_DispatchThreadID; uint3 group : SV_GroupID; };

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain(In i, uint index : SV_GroupIndex)
{
    float4 c = mul(u_Big.m, u_Tex.SampleLevel(float2(0, 0), 0));
    u_Img[i.id.xy] = c;
    u_Out.Store(index * 4, uint(c.x) + i.group.x);
}
)"));
    REQUIRE(shader);
    const auto storage = CreateRef<FakeBuffer>(BufferUsage::StorageBuffer);
    const auto flat    = CreateRef<FakeTexture>(TextureType::Texture2D);
    const auto cube    = CreateRef<FakeTexture>(TextureType::TextureCube);
    const auto sampler = CreateRef<Sampler>();

    CHECK_FALSE(shader->SetBuffer("u_Tex", storage));
    CHECK_FALSE(shader->SetBuffer("u_Img", storage));
    CHECK_FALSE(shader->SetTexture("u_Out", flat, sampler));
    CHECK_FALSE(shader->SetStorageTexture("u_Out", flat));
    CHECK_FALSE(shader->SetTexture("u_Img", flat, sampler));
    CHECK_FALSE(shader->SetStorageTexture("u_Tex", flat));
    CHECK_FALSE(shader->SetTexture("u_Big", flat, sampler));
    CHECK_FALSE(shader->SetTexture("u_Tex", cube, sampler));
    CHECK_FALSE(shader->SetStorageTexture("u_Img", cube));
    CHECK_FALSE(shader->SetStorageTexture("u_Img", flat, 2));
    CHECK_FALSE(shader->SetBuffer("u_Big", CreateRef<FakeBuffer>(BufferUsage::UniformBuffer, 16)));
    CHECK(shader->GetError().find("64 bytes") != std::string::npos);

    CHECK(shader->SetBuffer("u_Big", CreateRef<FakeBuffer>(BufferUsage::UniformBuffer, 64)));
    CHECK(shader->SetBuffer("u_Out", storage));
    CHECK(shader->SetTexture("u_Tex", flat, sampler));
    CHECK(shader->SetStorageTexture("u_Img", flat, 1));
    CHECK_FALSE(shader->Dispatch(0));
    CHECK_FALSE(shader->Dispatch(1, 1, 0));
    CHECK(device->R.Dispatches == 0);
    CHECK(shader->Dispatch(1));
}

TEST_CASE("Compute: declarations that cannot be bound by name are refused at load") {
    TempDir dir;
    const auto device = CreateRef<FakeDevice>();
    const std::string body = "\n[shader(\"compute\")] [numthreads(1, 1, 1)] void computeMain";
    const auto refusal = [&](const std::string& source) {
        std::string error;
        CHECK_FALSE(ComputeShader::Load(device, dir.Write("Bad.slang", source), &error));
        return error;
    };
    const auto names = [&](const std::string& source, const char* name) {
        const std::string error = refusal(source);
        INFO(error);
        CHECK(error.find(name) != std::string::npos);
    };
    const std::string out = "[[vk::binding(0, 0)]] RWStructuredBuffer<uint> u_Out;\n";

    names(out + "uniform uint u_Loose;" + body + "() { u_Out[0] = u_Loose; }", "'u_Loose'");
    names(out + body + "(uniform uint u_Entry) { u_Out[0] = u_Entry; }", "'u_Entry'");
    names(out + "struct P { uint v; }; ParameterBlock<P> u_Block;" + body + "() { u_Out[0] = u_Block.v; }", "'u_Block'");
    names("RWStructuredBuffer<uint> u_Array[2];" + body + "() { u_Array[0][0] = 1; }", "'u_Array'");
    names(out + "Texture2D u_Separate;" + body + "() { u_Out[0] = uint(u_Separate.Load(int3(0, 0, 0)).x); }", "'u_Separate'");
    names(out + "struct S { Sampler2D t; }; ConstantBuffer<S> u_Nested;" + body +
          "() { u_Out[0] = uint(u_Nested.t.SampleLevel(float2(0, 0), 0).x); }", "'u_Nested'");

    const std::string copy = body + "() { u_Out[0] = u_P.v; }";
    names("struct P { uint v; }; ConstantBuffer<P> u_P : register(b0); RWStructuredBuffer<uint> u_Out : register(u0);" + copy,
          "binding number");
    names("struct P { uint v; }; [[vk::binding(0, 0)]] ConstantBuffer<P> u_P; [[vk::binding(0, 1)]] RWStructuredBuffer<uint> u_Out;" + copy,
          "binding number");
}

// Needs a window and a GPU, so it only runs when asked:
//   ECHELON_GPU_TESTS=1 EchelonTests -tc="Compute*GPU*"
TEST_CASE("Compute: fill and read back on the GPU with the virtual renderer") {
    if (!std::getenv("ECHELON_GPU_TESTS")) {
        MESSAGE("skipped: set ECHELON_GPU_TESTS=1 (opens a window)");
        return;
    }
    const uint64_t logStart = LogBuffer::Get().LatestSeq();

    auto window = Window::Create();
    REQUIRE(window);
    REQUIRE(GraphicsAPI::Init());
    Renderer::Get().Select("NoSuchRenderer");
    Renderer::Get().Init(*window);
    REQUIRE(Renderer::Get().GetActive());
    CHECK(Renderer::Get().GetActive()->GetInfo().Name == "Virtual renderer");

    {
        TempDir dir;
        const auto device = GraphicsAPI::GetDevice();
        const auto fill   = ComputeShader::Load(device, dir.Write("Fill.slang", k_Fill));
        const auto write  = ComputeShader::Load(device, dir.Write("ToTexture.slang", k_ToTexture));
        const auto sample = ComputeShader::Load(device, dir.Write("FromTexture.slang", k_FromTexture));
        REQUIRE((fill && write && sample));

        const uint32_t params[4] = { 1000, 3, 0, 0 };
        BufferDesc bd;
        bd.Size = sizeof(params); bd.Usage = BufferUsage::UniformBuffer; bd.InitialData = params;
        const auto uniform = device->CreateBuffer(bd);
        // GPUOnly on purpose: readback must not depend on how the buffer was created.
        bd.Size = 64 * sizeof(uint32_t); bd.Usage = BufferUsage::StorageBuffer; bd.InitialData = nullptr;
        const auto filled  = device->CreateBuffer(bd);
        const auto sampled = device->CreateBuffer(bd);

        TextureDesc td;
        td.Type = TextureType::StorageTexture; td.Width = 8; td.Height = 8;
        td.Usage = TextureUsage::Storage | TextureUsage::Sampled;
        const auto image = device->CreateTexture(td);
        SamplerDesc sd;
        sd.MinFilter = sd.MagFilter = FilterMode::Nearest;

        REQUIRE(fill->SetBuffer("u_Params", uniform));
        REQUIRE(fill->SetBuffer("u_Out", filled));
        REQUIRE(fill->Dispatch(1));

        uint32_t values[64] = {};
        REQUIRE(filled->GetData(values, sizeof(values)));
        for (uint32_t i = 0; i < 64; ++i)
            CHECK(values[i] == 1000 + i * 3);

        uint32_t tail = 0;
        CHECK(filled->GetData(&tail, sizeof(tail), 63 * sizeof(uint32_t)));
        CHECK(tail == 1189);
        CHECK_FALSE(filled->GetData(&tail, sizeof(tail), 64 * sizeof(uint32_t)));

        REQUIRE(write->SetBuffer("u_In", filled));
        REQUIRE(write->SetStorageTexture("u_Image", image));
        REQUIRE(write->Dispatch(1));
        REQUIRE(sample->SetTexture("u_Source", image, device->CreateSampler(sd)));
        REQUIRE(sample->SetBuffer("u_Out", sampled));
        REQUIRE(sample->Dispatch(1));

        REQUIRE(sampled->GetData(values, sizeof(values)));
        for (uint32_t i = 0; i < 64; ++i)
            CHECK(values[i] == (((1000 + i * 3) & 255) | ((i % 8) << 8) | ((i / 8) << 16)));
        // A mapped buffer cannot be read back.
        REQUIRE(filled->Map());
        CHECK_FALSE(filled->GetData(values, 4));
        filled->Unmap();
        CHECK(filled->GetData(values, 4));

        // Storage writes reach every layer of a 3D texture.
        const auto write3d = ComputeShader::Load(device, dir.Write("Write3D.slang", R"(
[[vk::binding(0, 0)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> u_Volume;
[shader("compute")] [numthreads(2, 2, 2)]
void computeMain(uint3 id : SV_DispatchThreadID) { u_Volume[id] = float4((id.z + 1) * 10 / 255.0, 0, 0, 1); }
)"));
        const auto read3d = ComputeShader::Load(device, dir.Write("Read3D.slang", R"(
[[vk::binding(0, 0)]] Sampler3D u_Volume;
[[vk::binding(1, 0)]] RWStructuredBuffer<uint> u_Out;
[shader("compute")] [numthreads(2, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID) { u_Out[id.x] = uint(round(u_Volume.SampleLevel(float3(0.25, 0.25, 0.25 + 0.5 * id.x), 0).r * 255.0)); }
)"));
        REQUIRE((write3d && read3d));
        td.Type = TextureType::Texture3D; td.Width = td.Height = td.Depth = 2;
        const auto volume = device->CreateTexture(td);
        REQUIRE(write3d->SetStorageTexture("u_Volume", volume));
        REQUIRE(write3d->Dispatch(1));
        REQUIRE(read3d->SetTexture("u_Volume", volume, device->CreateSampler(sd)));
        REQUIRE(read3d->SetBuffer("u_Out", sampled));
        REQUIRE(read3d->Dispatch(1));
        REQUIRE(sampled->GetData(values, 2 * sizeof(uint32_t)));
        CHECK(values[0] == 10);
        CHECK(values[1] == 20);

        MESSAGE("GPU read back: first " << 1000 << ", last " << tail << ", last sampled " << values[63]);
    }

    Renderer::Get().Shutdown();
    GraphicsAPI::Shutdown();
    window.reset();

    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(logStart, entries);
    // Info lines are driver chatter: NVIDIA notes every readback from video memory.
    for (const auto& entry : entries)
        CHECK_MESSAGE((entry.Level < LogLevel::Warn || entry.Message.find("[OpenGL]") == std::string::npos), entry.Message);
}
