#include <doctest.h>

#include "Echelon/GraphicsAPI/CommandBuffer.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/RenderPass.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "RendererBase/RenderGraph.hpp"
#include "RendererBase/RenderPassGraph.hpp"

#include <cmath>
#include <limits>

using namespace Echelon;

namespace {

    class FakeTexture : public Texture {
    public:
        FakeTexture(uint32_t width, uint32_t height, TextureFormat format = TextureFormat::RGBA8_UNORM)
            : m_Width(width), m_Height(height), m_Format(format) {}
        uint32_t      GetWidth() const override { return m_Width; }
        uint32_t      GetHeight() const override { return m_Height; }
        uint32_t      GetDepth() const override { return 1; }
        uint32_t      GetMipLevels() const override { return 1; }
        TextureType   GetType() const override { return TextureType::RenderTarget; }
        TextureFormat GetFormat() const override { return m_Format; }
        void          SetData(const void*, uint64_t, uint32_t, uint32_t) override {}
    private:
        uint32_t      m_Width, m_Height;
        TextureFormat m_Format;
    };

    class FakeFramebuffer : public Framebuffer {
    public:
        explicit FakeFramebuffer(const FramebufferDesc& desc) : m_Desc(desc) {
            // Like the OpenGL back end: multisampled depth is not a texture.
            if (desc.HasDepthAttachment && desc.Samples <= 1)
                m_Depth = desc.DepthAttachment.ExistingTexture
                    ? desc.DepthAttachment.ExistingTexture
                    : CreateRef<FakeTexture>(desc.Width, desc.Height, desc.DepthAttachment.Format);
        }
        uint32_t     GetWidth() const override { return m_Desc.Width; }
        uint32_t     GetHeight() const override { return m_Desc.Height; }
        uint32_t     GetColorAttachmentCount() const override { return static_cast<uint32_t>(m_Desc.ColorAttachments.size()); }
        bool         HasDepthAttachment() const override { return m_Desc.HasDepthAttachment; }
        uint32_t     GetSamples() const override { return m_Desc.Samples; }
        Ref<Texture> GetColorAttachment(uint32_t) const override { return nullptr; }
        Ref<Texture> GetDepthAttachment() const override { return m_Depth; }
        void         Resize(uint32_t, uint32_t) override {}
    private:
        FramebufferDesc m_Desc;
        Ref<Texture>    m_Depth;
    };

    class FakeRenderPass : public RenderPass {
    public:
        uint32_t           GetColorAttachmentCount() const override { return 0; }
        bool               HasDepthAttachment() const override { return false; }
        const std::string& GetDebugName() const override { return m_Name; }
    private:
        std::string m_Name;
    };

    class FakeCommandBuffer : public CommandBuffer {
    public:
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
        void Dispatch(uint32_t, uint32_t, uint32_t) override {}
        void SetViewport(const Viewport&) override {}
        void SetScissor(const ScissorRect&) override {}
    };

    // Compiling a graph only needs framebuffers to be non-null; their descriptions are kept.
    class FakeDevice : public Device {
    public:
        std::vector<FramebufferDesc> Framebuffers;
        bool RefuseFramebuffers = false;

        Ref<Buffer>              CreateBuffer(const BufferDesc&) override { return nullptr; }
        Ref<Texture>             CreateTexture(const TextureDesc&) override { return nullptr; }
        Ref<Sampler>             CreateSampler(const SamplerDesc&) override { return nullptr; }
        Ref<Shader>              CreateShader(const ShaderDesc&) override { return nullptr; }
        Ref<Pipeline>            CreatePipeline(const PipelineDesc&) override { return nullptr; }
        Ref<ComputePipeline>     CreateComputePipeline(const ComputePipelineDesc&) override { return nullptr; }
        Ref<RenderPass>          CreateRenderPass(const RenderPassDesc&) override { return CreateRef<FakeRenderPass>(); }
        Ref<Framebuffer>         CreateFramebuffer(const FramebufferDesc& d) override {
            Framebuffers.push_back(d);
            return RefuseFramebuffers ? nullptr : CreateRef<FakeFramebuffer>(d);
        }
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

    // Compiles `desc`; `errors` receives what was logged.
    bool Compile(RenderPassGraph& graph, const RenderPipelineDesc& desc, std::string& errors) {
        auto& buffer = LogBuffer::Get();
        const uint64_t before = buffer.LatestSeq();
        const bool ok = graph.CompileFrom(desc, CreateRef<FakeDevice>());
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

TEST_CASE("RenderPassGraph: $backbuffer is the given output, only where a pass names it") {
    RenderPipelineDesc d;
    d.Resources = { Resource("hdr", TextureFormat::RGBA16_FLOAT), Resource("normals", TextureFormat::RGBA16_FLOAT),
                    Resource("depth", TextureFormat::D32_FLOAT) };
    d.Passes = { Pass("forward", "hdr"), Pass("post", "normals") };
    AttachmentRef color;
    color.Resource = kBackbufferResource;
    d.Passes[1].ColorOutputs.push_back(color);
    AttachmentRef depth;
    depth.Resource = "depth";
    d.Passes[1].DepthOutput = depth;
    d.Passes[1].Samples     = 4;

    auto device = CreateRef<FakeDevice>();
    RenderPassGraph graph;
    REQUIRE(graph.CompileFrom(d, device));
    CHECK(device->Framebuffers.size() == 1);   // no output yet: only "forward"

    device->Framebuffers.clear();
    const Ref<Texture> first = CreateRef<FakeTexture>(64, 32);
    graph.SetOutput(first);
    CHECK(graph.GetWidth() == 64);
    CHECK(graph.GetHeight() == 32);
    REQUIRE(device->Framebuffers.size() == 2);
    CHECK(device->Framebuffers[0].Width == 64);
    CHECK_FALSE(device->Framebuffers[0].ColorAttachments[0].ExistingTexture);

    const FramebufferDesc post = device->Framebuffers[1];
    REQUIRE(post.ColorAttachments.size() == 2);
    CHECK_FALSE(post.ColorAttachments[0].ExistingTexture);
    CHECK(post.ColorAttachments[0].Format == TextureFormat::RGBA16_FLOAT);
    CHECK(post.ColorAttachments[1].ExistingTexture == first);
    CHECK(post.ColorAttachments[1].Format == TextureFormat::RGBA8_UNORM);
    CHECK(post.HasDepthAttachment);
    CHECK(post.DepthAttachment.Format == TextureFormat::D32_FLOAT);
    CHECK(post.Samples == 4);

    device->Framebuffers.clear();
    graph.SetOutput(first);
    CHECK(device->Framebuffers.empty());

    // Another texture of the same size: only the pass that writes it is rebuilt.
    const Ref<Texture> second = CreateRef<FakeTexture>(64, 32);
    graph.SetOutput(second);
    REQUIRE(device->Framebuffers.size() == 1);
    CHECK(device->Framebuffers[0].ColorAttachments[1].ExistingTexture == second);

    // A recompile (hot reload) keeps the output.
    device->Framebuffers.clear();
    REQUIRE(graph.CompileFrom(d, device));
    REQUIRE(device->Framebuffers.size() == 2);
    CHECK(device->Framebuffers[1].ColorAttachments[1].ExistingTexture == second);
}

TEST_CASE("RenderPassGraph: an output the driver refuses is reported to the caller") {
    RenderPipelineDesc d;
    d.Passes.push_back(Pass("forward", kBackbufferResource));
    RenderPassGraph graph;
    auto device = CreateRef<FakeDevice>();
    REQUIRE(graph.CompileFrom(d, device));   // no framebuffer yet, so nothing to refuse

    device->RefuseFramebuffers = true;
    CHECK_FALSE(graph.SetOutput(CreateRef<FakeTexture>(8, 8)));
    CHECK_FALSE(graph.CompileFrom(d, device));
    device->RefuseFramebuffers = false;
    CHECK(graph.CompileFrom(d, device));
    CHECK(graph.SetOutput(CreateRef<FakeTexture>(16, 8)));
}

TEST_CASE("RenderPassGraph: later $backbuffer passes") {
    RenderPipelineDesc d;
    d.Resources = { Resource("depth", TextureFormat::D32_FLOAT), Resource("mask", TextureFormat::R8_UNORM) };
    d.Passes    = { Pass("forward", kBackbufferResource), Pass("overlay", kBackbufferResource) };
    AttachmentRef depth;
    depth.Resource = "depth";
    d.Passes[0].DepthOutput = depth;

    auto device = CreateRef<FakeDevice>();
    RenderPassGraph graph;
    graph.SetOutput(CreateRef<FakeTexture>(8, 8));

    SUBCASE("one that only adds to the picture shares the first one's depth and samples") {
        REQUIRE(graph.CompileFrom(d, device));
        CHECK(device->Framebuffers.size() == 1);
    }
    SUBCASE("one with another colour output gets its own framebuffer") {
        AttachmentRef mask;
        mask.Resource = "mask";
        d.Passes[1].ColorOutputs.push_back(mask);
        SUBCASE("alone") {
            REQUIRE(graph.CompileFrom(d, device));
            CHECK(device->Framebuffers.size() == 2);
        }
        SUBCASE("and the next one does not go back to the first one's samples") {
            d.Passes[0].Samples = 4;
            d.Passes.push_back(Pass("last", kBackbufferResource));
            Ref<Framebuffer> targets[3];
            for (size_t i = 0; i < 3; ++i)
                graph.SetExecuteCallback(d.Passes[i].Name,
                    [&targets, i](CommandBuffer&, const PassContext& ctx) { targets[i] = ctx.Target; });
            REQUIRE(graph.CompileFrom(d, device));
            graph.Execute(CreateRef<FakeCommandBuffer>());
            CHECK(targets[1] != targets[0]);
            CHECK(targets[2] == targets[1]);
        }
    }
    SUBCASE("one that reads an output of the first does not draw into the framebuffer it reads") {
        PassInput in;
        SUBCASE("colour") {
            AttachmentRef mask;
            mask.Resource = "mask";
            d.Passes[0].ColorOutputs.push_back(mask);
            in.Resource = "mask";
        }
        SUBCASE("depth") { in.Resource = "depth"; }
        d.Passes[1].Inputs.push_back(in);
        REQUIRE(graph.CompileFrom(d, device));
        CHECK(device->Framebuffers.size() == 2);
    }
}

TEST_CASE("RenderPassGraph: a later $backbuffer pass with its own framebuffer keeps the picture so far") {
    RenderPipelineDesc d;
    d.Resources = { Resource("depth", TextureFormat::D24_UNORM_S8_UINT), Resource("mask", TextureFormat::R8_UNORM) };
    d.Passes    = { Pass("forward", kBackbufferResource), Pass("overlay", kBackbufferResource) };
    d.Passes[1].Samples = 4;
    AttachmentRef depth;
    depth.Resource = "depth";
    AttachmentRef mask;
    mask.Resource = "mask";

    auto device = CreateRef<FakeDevice>();
    RenderPassGraph graph;
    graph.SetOutput(CreateRef<FakeTexture>(8, 8));

    SUBCASE("loading the picture turns multisampling off") {
        SUBCASE("own depth") { d.Passes[1].DepthOutput = depth; }
        SUBCASE("extra colour, $backbuffer second") {
            d.Passes[1].ColorOutputs.insert(d.Passes[1].ColorOutputs.begin(), mask);
        }
        d.Passes[1].ColorOutputs.back().Load = LoadOp::Load;
        REQUIRE(graph.CompileFrom(d, device));
        REQUIRE(device->Framebuffers.size() == 2);
        CHECK(device->Framebuffers[1].Samples == 1);
    }
    SUBCASE("clearing it does not") {
        d.Passes[1].ColorOutputs[0].Load = LoadOp::Clear;
        d.Passes[1].DepthOutput          = depth;
        REQUIRE(graph.CompileFrom(d, device));
        REQUIRE(device->Framebuffers.size() == 2);
        CHECK(device->Framebuffers[1].Samples == 4);
    }
}

TEST_CASE("RenderPassGraph: later $backbuffer passes are tested against the first one's depth") {
    RenderPipelineDesc d;
    d.Resources = { Resource("depth", TextureFormat::D24_UNORM_S8_UINT), Resource("mask", TextureFormat::R8_UNORM) };
    d.Passes    = { Pass("forward", kBackbufferResource), Pass("middle", kBackbufferResource),
                    Pass("last", kBackbufferResource) };
    AttachmentRef depth;
    depth.Resource = "depth";
    d.Passes[0].DepthOutput = depth;
    AttachmentRef mask;
    mask.Resource = "mask";
    d.Passes[1].ColorOutputs.push_back(mask);   // needs its own framebuffer

    auto device = CreateRef<FakeDevice>();
    Ref<Framebuffer> targets[3];
    RenderPassGraph graph;
    graph.SetOutput(CreateRef<FakeTexture>(8, 8));
    for (size_t i = 0; i < 3; ++i)
        graph.SetExecuteCallback(d.Passes[i].Name,
            [&targets, i](CommandBuffer&, const PassContext& ctx) { targets[i] = ctx.Target; });
    PassInput readDepth;
    readDepth.Resource = "depth";

    SUBCASE("also through a pass with its own framebuffer") {
        REQUIRE(graph.CompileFrom(d, device));
        graph.Execute(CreateRef<FakeCommandBuffer>());
        REQUIRE(targets[0]->GetDepthAttachment());
        CHECK(targets[1] != targets[0]);
        CHECK(targets[1]->GetDepthAttachment() == targets[0]->GetDepthAttachment());
        CHECK(device->Framebuffers[1].DepthAttachment.Format == TextureFormat::D24_UNORM_S8_UINT);
        CHECK(targets[2] == targets[1]);
    }
    SUBCASE("a declared depth is filled from it only with load: load") {
        d.Resources.push_back(Resource("depth2", TextureFormat::D32_FLOAT));
        depth.Resource = "depth2";
        bool load = false;
        SUBCASE("load")  { load = true; }
        SUBCASE("clear") {}
        depth.Load = load ? LoadOp::Load : LoadOp::Clear;
        d.Passes[1].DepthOutput = depth;
        REQUIRE(graph.CompileFrom(d, device));
        graph.Execute(CreateRef<FakeCommandBuffer>());
        CHECK((targets[1]->GetDepthAttachment() == targets[0]->GetDepthAttachment()) == load);
    }
    SUBCASE("not when the pass reads that depth") {
        d.Passes[1].Inputs.push_back(readDepth);
        REQUIRE(graph.CompileFrom(d, device));
        graph.Execute(CreateRef<FakeCommandBuffer>());
        CHECK_FALSE(targets[1]->GetDepthAttachment());
    }
    SUBCASE("not when the last pass reads the depth that the middle one borrowed") {
        d.Passes[2].Inputs.push_back(readDepth);
        REQUIRE(graph.CompileFrom(d, device));
        graph.Execute(CreateRef<FakeCommandBuffer>());
        CHECK(targets[2] != targets[1]);
        CHECK_FALSE(targets[2]->GetDepthAttachment());
    }
    SUBCASE("multisampled depth cannot be attached") {
        d.Passes[0].Samples = 4;
        REQUIRE(graph.CompileFrom(d, device));
        graph.Execute(CreateRef<FakeCommandBuffer>());
        CHECK_FALSE(targets[1]->GetDepthAttachment());
    }
}

TEST_CASE("RenderPassGraph: an empty pipeline still gets the output, to clear it") {
    auto device = CreateRef<FakeDevice>();
    RenderPassGraph graph;
    REQUIRE(graph.CompileFrom({}, device));
    CHECK(device->Framebuffers.empty());

    const Ref<Texture> output = CreateRef<FakeTexture>(8, 8);
    graph.SetOutput(output);
    REQUIRE(device->Framebuffers.size() == 1);
    CHECK(device->Framebuffers[0].ColorAttachments[0].ExistingTexture == output);
}

TEST_CASE("RenderPassGraph: duplicate and empty names are rejected") {
    RenderPipelineDesc d;
    d.Resources = { Resource("hdr", TextureFormat::RGBA16_FLOAT) };
    d.Passes    = { Pass("forward", "hdr"), Pass("post", kBackbufferResource) };

    SUBCASE("duplicate resource") {
        d.Resources.push_back(Resource("hdr", TextureFormat::RGBA8_UNORM));
        CheckRejected(d, "'hdr' is declared more than once");
    }
    SUBCASE("two writers of one resource") {
        d.Passes.push_back(Pass("other", "hdr"));
        CheckRejected(d, "'hdr' written by more than one pass");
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

TEST_CASE("RenderPassGraph: a pass draws to the output only when its first colour output is $backbuffer") {
    auto device = CreateRef<FakeDevice>();
    RenderPipelineDesc desc;
    desc.Resources.push_back({});
    desc.Resources.back().Name = "hdr";

    PassDesc forward;
    forward.Name = "forward";
    forward.ColorOutputs.push_back({});
    forward.ColorOutputs.back().Resource = "hdr";
    PassDesc present;
    present.Name = "present";
    present.ColorOutputs.push_back({});
    present.ColorOutputs.back().Resource = kBackbufferResource;
    desc.Passes = { forward, present };

    RenderPassGraph graph;
    REQUIRE(graph.CompileFrom(desc, device));
    CHECK_FALSE(graph.DrawsToOutput("forward"));
    CHECK(graph.DrawsToOutput("present"));
    CHECK_FALSE(graph.DrawsToOutput("missing"));
}
