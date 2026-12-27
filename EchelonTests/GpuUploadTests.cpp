#include <doctest.h>

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Mesh/Mesh.hpp"
#include "Echelon/Asset/Mesh/Primitives.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/Asset/Texture/TextureAsset.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"

using namespace Echelon;

namespace {

    class FakeBuffer : public Buffer {
    public:
        explicit FakeBuffer(const BufferDesc& desc) : m_Desc(desc) {}
        void*       Map() override { return nullptr; }
        void        Unmap() override {}
        void        SetData(const void*, uint64_t, uint64_t) override {}
        uint64_t    GetSize() const override { return m_Desc.Size; }
        BufferUsage GetUsage() const override { return m_Desc.Usage; }
    private:
        BufferDesc m_Desc;
    };

    class FakeTexture : public Texture {
    public:
        explicit FakeTexture(const TextureDesc& desc) : m_Desc(desc) {}
        uint32_t      GetWidth() const override { return m_Desc.Width; }
        uint32_t      GetHeight() const override { return m_Desc.Height; }
        uint32_t      GetDepth() const override { return 1; }
        uint32_t      GetMipLevels() const override { return m_Desc.MipLevels; }
        TextureType   GetType() const override { return m_Desc.Type; }
        TextureFormat GetFormat() const override { return m_Desc.Format; }
        void          SetData(const void*, uint64_t size, uint32_t, uint32_t) override { Uploaded = size; }
        uint64_t Uploaded = 0;
    private:
        TextureDesc m_Desc;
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

    class FakeDevice : public Device {
    public:
        bool LinkFails    = false;
        int  LinkAttempts = 0;

        Ref<Buffer>  CreateBuffer(const BufferDesc& d) override { return CreateRef<FakeBuffer>(d); }
        Ref<Texture> CreateTexture(const TextureDesc& d) override { return CreateRef<FakeTexture>(d); }
        Ref<Shader>  CreateShader(const ShaderDesc&) override {
            ++LinkAttempts;
            return LinkFails ? nullptr : CreateRef<FakeShader>();
        }
        Ref<Sampler>             CreateSampler(const SamplerDesc&) override { return nullptr; }
        Ref<Pipeline>            CreatePipeline(const PipelineDesc&) override { return nullptr; }
        Ref<ComputePipeline>     CreateComputePipeline(const ComputePipelineDesc&) override { return nullptr; }
        Ref<RenderPass>          CreateRenderPass(const RenderPassDesc&) override { return nullptr; }
        Ref<Framebuffer>         CreateFramebuffer(const FramebufferDesc&) override { return nullptr; }
        Ref<CommandBuffer>       CreateCommandBuffer() override { return nullptr; }
        Ref<Swapchain>           CreateSwapchain(const SwapchainDesc&) override { return nullptr; }
        Ref<DescriptorSetLayout> CreateDescriptorSetLayout(const DescriptorSetLayoutDesc&) override { return nullptr; }
        Ref<DescriptorSet>       AllocateDescriptorSet(const Ref<DescriptorSetLayout>&) override { return nullptr; }
        void                     WaitIdle() override {}
    };

} // namespace

TEST_CASE("GraphicsAPI: there is no device before Init") {
    CHECK(GraphicsAPI::Get() == nullptr);
    CHECK(GraphicsAPI::GetDevice() == nullptr);
}

TEST_CASE("Assets upload with only a device") {
    FakeDevice device;

    SUBCASE("mesh") {
        auto mesh = MeshPrimitives::CreateCube();
        CHECK_FALSE(mesh->IsValid());
        mesh->UploadGPU(device);
        CHECK(mesh->IsValid());
        REQUIRE(mesh->GetVertexBuffer());
        CHECK(mesh->GetVertexBuffer()->GetSize() == mesh->GetVertices().size() * sizeof(MeshVertex));
        CHECK(mesh->GetIndexBuffer());
    }
    SUBCASE("texture") {
        TextureAsset texture;
        texture.SetData(std::vector<uint8_t>(2 * 2 * 4), 2, 2, TextureFormat::RGBA8_UNORM);
        texture.UploadGPU(device);
        REQUIRE(texture.IsValid());
        CHECK(std::static_pointer_cast<FakeTexture>(texture.GetGpuTexture())->Uploaded == 16);
    }
    SUBCASE("shader") {
        ShaderDesc desc;
        desc.Stages.emplace_back();
        ShaderAsset shader;
        shader.SetDesc(desc);
        shader.UploadGPU(device);
        CHECK(shader.IsValid());
    }
}

TEST_CASE("ShaderAsset: a failed link is retried only after new data") {
    FakeDevice device;
    device.LinkFails = true;
    ShaderDesc desc;
    desc.Stages.emplace_back();
    ShaderAsset shader;
    shader.SetDesc(desc);
    shader.UploadGPU(device);
    shader.UploadGPU(device);
    CHECK(device.LinkAttempts == 1);
    CHECK_FALSE(shader.IsValid());

    auto fresh = CreateRef<ShaderAsset>();
    fresh->SetDesc(desc);
    shader.ReloadFrom(fresh);
    device.LinkFails = false;
    shader.UploadGPU(device);
    CHECK(device.LinkAttempts == 2);
    CHECK(shader.IsValid());
}

TEST_CASE("AssetManager: assets loaded before the device upload once, and survive a renderer change") {
    auto& assets = AssetManager::Get();
    const auto mesh = assets.GetMesh(
        assets.RegisterPrimitive("GpuUploadMesh", AssetType::Mesh, [] { return MeshPrimitives::CreateCube(); }));
    REQUIRE(mesh);
    CHECK_FALSE(mesh->IsValid());

    FakeDevice device;
    assets.UploadLoaded(device);
    CHECK(mesh->IsValid());
    const auto vertices = mesh->GetVertexBuffer();
    const auto indices  = mesh->GetIndexBuffer();

    const uint64_t epoch = assets.GetEpoch();
    assets.OnRendererChanged();
    CHECK(assets.GetEpoch() == epoch + 1);
    CHECK(mesh->GetVertexBuffer() == vertices);
    CHECK(mesh->GetIndexBuffer() == indices);
}
