#include <doctest.h>

#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Render/RenderGraph.hpp"
#include "Render/RenderPassGraph.hpp"

#include <cmath>
#include <limits>

using namespace Echelon;

namespace {

    class FakeFramebuffer : public Framebuffer {
    public:
        explicit FakeFramebuffer(const FramebufferDesc& desc) : m_Desc(desc) {}
        uint32_t     GetWidth() const override { return m_Desc.Width; }
        uint32_t     GetHeight() const override { return m_Desc.Height; }
        uint32_t     GetColorAttachmentCount() const override { return static_cast<uint32_t>(m_Desc.ColorAttachments.size()); }
        bool         HasDepthAttachment() const override { return m_Desc.HasDepthAttachment; }
        uint32_t     GetSamples() const override { return m_Desc.Samples; }
        Ref<Texture> GetColorAttachment(uint32_t) const override { return nullptr; }
        Ref<Texture> GetDepthAttachment() const override { return nullptr; }
        void         Resize(uint32_t, uint32_t) override {}
        // Succeeds only when the format fits, so a test can tell which format was used.
        bool ReadPixel(uint32_t index, int32_t, int32_t, void*, uint32_t outSize) override {
            return outSize == TexelSize(m_Desc.ColorAttachments[index].Format);
        }
    private:
        FramebufferDesc m_Desc;
    };

    // Compiling a graph only needs framebuffers to be non-null.
    class FakeDevice : public Device {
    public:
        Ref<Buffer>              CreateBuffer(const BufferDesc&) override { return nullptr; }
        Ref<Texture>             CreateTexture(const TextureDesc&) override { return nullptr; }
        Ref<Sampler>             CreateSampler(const SamplerDesc&) override { return nullptr; }
        Ref<Shader>              CreateShader(const ShaderDesc&) override { return nullptr; }
        Ref<Pipeline>            CreatePipeline(const PipelineDesc&) override { return nullptr; }
        Ref<ComputePipeline>     CreateComputePipeline(const ComputePipelineDesc&) override { return nullptr; }
        Ref<RenderPass>          CreateRenderPass(const RenderPassDesc&) override { return nullptr; }
        Ref<Framebuffer>         CreateFramebuffer(const FramebufferDesc& d) override { return CreateRef<FakeFramebuffer>(d); }
        Ref<CommandBuffer>       CreateCommandBuffer() override { return nullptr; }
        Ref<Swapchain>           CreateSwapchain(const SwapchainDesc&) override { return nullptr; }
        Ref<DescriptorSetLayout> CreateDescriptorSetLayout(const DescriptorSetLayoutDesc&) override { return nullptr; }
        Ref<DescriptorSet>       AllocateDescriptorSet(const Ref<DescriptorSetLayout>&) override { return nullptr; }
        void                     WaitIdle() override {}
    };

    ResourceDesc Resource(const std::string& name, TextureFormat format) {
        ResourceDesc r;
        r.Name   = name;
        r.Format = format;
        return r;
    }

    PassDesc Pass(const std::string& name, const std::string& output) {
        PassDesc p;
        p.Name = name;
        AttachmentRef color;
        color.Resource = output;
        p.ColorOutputs.push_back(color);
        return p;
    }

    // A project's forward pass merged with the editor's id pass, as RayRenderer does.
    RenderPipelineDesc ProjectWithIdPass() {
        RenderPipelineDesc d;
        d.Passes    = { Pass("forward", kBackbufferResource), Pass("editor_idpass", "editor_entityid") };
        d.Resources = { Resource("editor_entityid", TextureFormat::R32_UINT) };
        return d;
    }

    // Compiles `desc`; `errors` receives what was logged.
    bool Compile(RenderPassGraph& graph, const RenderPipelineDesc& desc, std::string& errors) {
        auto& buffer = LogBuffer::Get();
        const uint64_t before = buffer.LatestSeq();
        const bool ok = graph.CompileFrom(desc, CreateRef<FakeDevice>(), 64, 64);
        std::vector<LogEntry> entries;
        buffer.ReadSince(before, entries);
        for (const auto& e : entries)
            if (e.Level == LogLevel::Error) errors += e.Message + "\n";
        return ok;
    }

    void CheckRejected(const RenderPipelineDesc& desc, const std::string& expectedError) {
        RenderPassGraph graph;
        std::string errors;
        CHECK_FALSE(Compile(graph, desc, errors));
        CHECK_FALSE(graph.IsValid());
#ifndef ECHELON_DIST
        CAPTURE(errors);
        CHECK(errors.find(expectedError) != std::string::npos);
#else
        (void)expectedError;
#endif
    }

} // namespace

TEST_CASE("RenderPassGraph: a project pipeline and the editor's id pass compile together") {
    RenderPassGraph graph;
    std::string errors;
    REQUIRE(Compile(graph, ProjectWithIdPass(), errors));
    CHECK(errors.empty());

    uint32_t id = 0;
    CHECK(graph.ReadResourcePixel("editor_entityid", 1, 1, &id, sizeof(id)));
}

TEST_CASE("RenderPassGraph: a project cannot take over the editor's id target") {
    SUBCASE("by declaring a resource with its name") {
        auto d = ProjectWithIdPass();
        d.Resources.insert(d.Resources.begin(), Resource("editor_entityid", TextureFormat::RGBA32_FLOAT));
        CheckRejected(d, "'editor_entityid' is declared more than once");
    }
    SUBCASE("by writing to it from its own pass") {
        auto d = ProjectWithIdPass();
        d.Passes.insert(d.Passes.begin(), Pass("mine", "editor_entityid"));
        CheckRejected(d, "'editor_entityid' written by more than one pass");
    }
    SUBCASE("by naming a pass like the id pass") {
        auto d = ProjectWithIdPass();
        d.Passes.insert(d.Passes.begin(), Pass("editor_idpass", kBackbufferResource));
        CheckRejected(d, "more than one pass is named 'editor_idpass'");
    }
}

TEST_CASE("RenderPassGraph: duplicate and empty names are rejected") {
    RenderPipelineDesc d;
    d.Resources = { Resource("hdr", TextureFormat::RGBA16_FLOAT) };
    d.Passes    = { Pass("forward", "hdr"), Pass("post", kBackbufferResource) };

    SUBCASE("duplicate resource") {
        d.Resources.push_back(Resource("hdr", TextureFormat::RGBA8_UNORM));
        CheckRejected(d, "'hdr' is declared more than once");
    }
    SUBCASE("duplicate pass") {
        d.Passes[1].Name = "forward";
        CheckRejected(d, "more than one pass is named 'forward'");
    }
    SUBCASE("empty pass name") {
        d.Passes[1].Name.clear();
        CheckRejected(d, "a pass has no name");
    }
    SUBCASE("a disabled pass may share a name") {
        d.Passes.push_back(Pass("post", kBackbufferResource));
        d.Passes.back().Enabled = false;
        RenderPassGraph graph;
        std::string errors;
        CHECK(Compile(graph, d, errors));
        CHECK(errors.empty());
    }
}

TEST_CASE("TexelSize covers what a readback of each format writes") {
    CHECK(TexelSize(TextureFormat::Undefined) == 4);   // read back as RGBA8
    CHECK(TexelSize(TextureFormat::R8_UNORM) == 1);
    CHECK(TexelSize(TextureFormat::RG8_UNORM) == 2);
    CHECK(TexelSize(TextureFormat::RGBA8_UNORM) == 4);
    CHECK(TexelSize(TextureFormat::RGBA8_SRGB) == 4);
    CHECK(TexelSize(TextureFormat::BGRA8_UNORM) == 4);
    CHECK(TexelSize(TextureFormat::BGRA8_SRGB) == 4);
    CHECK(TexelSize(TextureFormat::R16_FLOAT) == 2);
    CHECK(TexelSize(TextureFormat::RG16_FLOAT) == 4);
    CHECK(TexelSize(TextureFormat::RGBA16_FLOAT) == 8);
    CHECK(TexelSize(TextureFormat::R32_FLOAT) == 4);
    CHECK(TexelSize(TextureFormat::RG32_FLOAT) == 8);
    CHECK(TexelSize(TextureFormat::RGBA32_FLOAT) == 16);
    CHECK(TexelSize(TextureFormat::R32_UINT) == 4);
    CHECK(TexelSize(TextureFormat::D16_UNORM) == 2);
    CHECK(TexelSize(TextureFormat::D24_UNORM_S8_UINT) == 4);
    CHECK(TexelSize(TextureFormat::D32_FLOAT) == 4);
    CHECK(TexelSize(TextureFormat::D32_FLOAT_S8_UINT) == 8);
}

TEST_CASE("Transparent sort key is never NaN") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    CHECK(TransparentSortKey({ 3, 4, 0 }, { 0, 0, 0 }) == 25.0f);
    CHECK_FALSE(std::isnan(TransparentSortKey({ nan, 0, 0 }, { 0, 0, 0 })));
    CHECK_FALSE(std::isnan(TransparentSortKey({ 0, 0, 0 }, { 0, nan, 0 })));
    CHECK_FALSE(std::isnan(TransparentSortKey({ inf, 0, 0 }, { inf, 0, 0 })));
}
