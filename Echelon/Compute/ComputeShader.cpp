#include "ComputeShader.hpp"

#include "Asset/Importers/Shader/ShaderImporter.hpp"
#include "Asset/Shader/ShaderAsset.hpp"
#include "Core/Log.hpp"
#include "GraphicsAPI/GraphicsAPI.hpp"

#include <algorithm>
#include <set>
#include <vector>

namespace Echelon {

    namespace {
        SamplerDimension DimensionOf(const Texture& texture) {
            switch (texture.GetType()) {
                case TextureType::TextureCube:  return SamplerDimension::TextureCube;
                case TextureType::Texture3D:    return SamplerDimension::Texture3D;
                case TextureType::TextureArray: return SamplerDimension::Texture2DArray;
                default:                        return SamplerDimension::Texture2D;
            }
        }
    }

    namespace {
        Ref<ComputeShader> Refuse(const std::string& name, const std::string& reason, std::string* error) {
            const std::string message = "Compute shader '" + name + "': " + reason;
            ECHELON_LOG_ERROR("{}", message);
            if (error)
                *error = message;
            return nullptr;
        }
    }

    Ref<ComputeShader> ComputeShader::Load(const Ref<Device>& device, const std::filesystem::path& path,
                                           std::string* error)
    {
        const auto fail = [&](const std::string& reason) { return Refuse(path.string(), reason, error); };

        if (!device)
            return fail("there is no graphics device");

        ShaderImporter importer;
        const ImportResult result = importer.Import(ImportContext(path));
        const auto asset = result.GetAs<ShaderAsset>();
        if (!asset)
            return fail(result.GetMessage() + (result.GetMessage().find("cannot open file") == std::string::npos
                ? "" : " If it imports a renderer's module, that renderer must be installed."));

        return Create(device, *asset, path.filename().string(), error);
    }

    Ref<ComputeShader> ComputeShader::Create(const Ref<Device>& device, ShaderAsset& asset,
                                             const std::string& name, std::string* error)
    {
        const auto fail = [&](const std::string& reason) { return Refuse(name, reason, error); };

        if (!device)
            return fail("there is no graphics device");

        const ShaderDesc& desc = asset.GetDesc();
        if (desc.Stages.size() != 1 || desc.Stages[0].Stage != ShaderStage::Compute)
            return fail("needs exactly one entry point, a [shader(\"compute\")] one");

        // Refused before Load hands it to the GPU: a driver may abort the process on some of these.
        if (!desc.Reflection.Unbindable.empty()) {
            std::string names;
            for (const auto& name : desc.Reflection.Unbindable)
                names += (names.empty() ? "'" : ", '") + name + "'";
            return fail("cannot bind " + names + ". Use top-level ConstantBuffer<>s, structured buffers, "
                        "combined textures and RWTextures; no loose or entry-point uniforms, ParameterBlocks or arrays.");
        }

        Ref<ComputeShader> shader(new ComputeShader());
        // Back ends key resources by binding number alone, so two on one number would overwrite each other.
        std::set<uint32_t> bindings;
        const auto add = [&](const std::string& name, const Slot& slot) {
            return bindings.insert(slot.Binding).second && shader->m_Slots.emplace(name, slot).second;
        };
        bool unique = true;
        for (const auto& buffer : desc.Reflection.UniformBuffers)
            unique &= add(buffer.Name, { buffer.Binding, true, ResourceKind::StorageBuffer,
                                         SamplerDimension::Texture2D, buffer.Size });
        for (const auto& resource : desc.Reflection.Samplers)
            unique &= add(resource.Name, { resource.Binding, false, resource.Kind, resource.Dimension });
        if (!unique)
            return fail("two resources share a binding number or a name (b0 and u0 are both binding 0); "
                        "give each its own [[vk::binding(n)]]");

        asset.UploadGPU(*device);   // does nothing for an asset the AssetManager already uploaded
        ComputePipelineDesc pipeline;
        pipeline.ComputeShader = asset.GetGpuShader();
        pipeline.DebugName     = desc.DebugName;
        if (!pipeline.ComputeShader)
            return fail("the GPU rejected it; the log says why");

        shader->m_Device   = device;
        shader->m_Name     = name;
        shader->m_Pipeline = device->CreateComputePipeline(pipeline);
        // shortcut: empty layout, which OpenGL ignores; a Vulkan back end needs the real bindings.
        shader->m_Set = device->AllocateDescriptorSet(device->CreateDescriptorSetLayout({}));
        return shader;
    }

    bool ComputeShader::Fail(const std::string& message)
    {
        m_Error = "Compute shader '" + m_Name + "': " + message;
        if (m_Logged.insert(m_Error).second)
            ECHELON_LOG_ERROR("{}", m_Error);
        return false;
    }

    std::string ComputeShader::NameAt(uint32_t binding) const
    {
        for (const auto& [name, slot] : m_Slots)
            if (slot.Binding == binding)
                return name;
        return {};
    }

    ComputeShader::Slot* ComputeShader::Find(const std::string& name)
    {
        const auto it = m_Slots.find(name);
        if (it != m_Slots.end())
            return &it->second;
        Fail("has no resource named '" + name + "'");
        return nullptr;
    }

    bool ComputeShader::SetBuffer(const std::string& name, const Ref<Buffer>& buffer)
    {
        Slot* slot = Find(name);
        if (!slot)
            return false;
        if (!slot->Uniform && slot->Kind != ResourceKind::StorageBuffer)
            return Fail("'" + name + "' is a texture, not a buffer");
        const BufferUsage needed = slot->Uniform ? BufferUsage::UniformBuffer : BufferUsage::StorageBuffer;
        if (!buffer || !HasFlag(buffer->GetUsage(), needed)
            || (!slot->Uniform && HasFlag(buffer->GetUsage(), BufferUsage::UniformBuffer)))
            return Fail("'" + name + "' needs a buffer with " +
                        (slot->Uniform ? "UniformBuffer usage" : "StorageBuffer (and not UniformBuffer) usage"));
        if (slot->Uniform && buffer->GetSize() < slot->Size)
            return Fail("'" + name + "' needs " + std::to_string(slot->Size) + " bytes, the buffer has " +
                        std::to_string(buffer->GetSize()));
        m_Set->SetBuffer(slot->Binding, buffer);
        slot->Bound = true;
        return true;
    }

    ComputeShader::Slot* ComputeShader::FindTexture(const std::string& name, ResourceKind kind,
                                                    const Ref<Texture>& texture)
    {
        Slot* slot = Find(name);
        if (!slot)
            return nullptr;
        if (slot->Uniform || slot->Kind != kind)
            Fail("'" + name + "' is not " +
                 (kind == ResourceKind::SampledTexture ? "a sampled texture" : "a storage texture (RWTexture)"));
        else if (!texture || DimensionOf(*texture) != slot->Dimension)
            Fail("'" + name + "' needs a texture of the declared type (2D, 3D, cube or 2D array)");
        else
            return slot;
        return nullptr;
    }

    bool ComputeShader::SetTexture(const std::string& name, const Ref<Texture>& texture, const Ref<Sampler>& sampler)
    {
        Slot* slot = FindTexture(name, ResourceKind::SampledTexture, texture);
        if (!slot)
            return false;
        if (!sampler)
            return Fail("'" + name + "' needs a sampler");
        m_Set->SetTexture(slot->Binding, texture, sampler);
        slot->Bound = true;
        return true;
    }

    bool ComputeShader::SetStorageTexture(const std::string& name, const Ref<Texture>& texture, uint32_t mipLevel)
    {
        Slot* slot = FindTexture(name, ResourceKind::StorageTexture, texture);
        if (!slot)
            return false;
        if (mipLevel >= texture->GetMipLevels())
            return Fail("'" + name + "': the texture has no mip level " + std::to_string(mipLevel));
        m_Set->SetStorageTexture(slot->Binding, texture, mipLevel);
        slot->Bound = true;
        return true;
    }

    bool ComputeShader::Dispatch(CommandBuffer& cmd, uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ)
    {
        if (!groupsX || !groupsY || !groupsZ)
            return Fail("not run, a group count is 0");

        std::vector<std::string> missing;
        for (const auto& [name, slot] : m_Slots)
            if (!slot.Bound)
                missing.push_back(name);
        if (!missing.empty()) {
            std::sort(missing.begin(), missing.end());
            std::string names;
            for (const auto& name : missing)
                names += (names.empty() ? "'" : ", '") + name + "'";
            return Fail("not run, nothing was bound to " + names +
                        ". No renderer inputs are supplied here: bind every resource the shader declares or imports.");
        }

        m_Set->Update();
        cmd.BindComputePipeline(m_Pipeline);
        cmd.BindDescriptorSet(m_Set);
        cmd.Dispatch(groupsX, groupsY, groupsZ);
        return true;
    }

    bool ComputeShader::Dispatch(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ)
    {
        const Ref<CommandBuffer> cmd = m_Device->CreateCommandBuffer();
        cmd->Begin();
        const bool ran = Dispatch(*cmd, groupsX, groupsY, groupsZ);
        cmd->End();
        if (ran)
            if (auto* graphics = GraphicsAPI::Get())
                graphics->Submit(cmd);
        return ran;
    }

} // namespace Echelon
