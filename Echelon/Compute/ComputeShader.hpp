#pragma once

/**
 * @file ComputeShader.hpp
 * @brief Run a .slang compute shader on the GPU, with or without a renderer.
 *
 *     auto device = GraphicsAPI::GetDevice();
 *     auto fill   = ComputeShader::Load(device, "Fill.slang");
 *     fill->SetBuffer("u_Out", buffer);      // names as written in the shader
 *     fill->Dispatch(groups);
 *     buffer->GetData(results.data(), bytes);
 *
 * The caller supplies every resource the shader declares: nothing comes from a renderer.
 * Declare only top-level ConstantBuffer<>s, structured or byte-address buffers,
 * combined textures (Sampler2D, Sampler3D, ...) and RWTextures, each on its own binding
 * number. Anything else (loose or entry-point `uniform`s, ParameterBlock<>, arrays,
 * separate samplers) is refused at Load.
 */

#include "Echelon/GraphicsAPI/Device.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace Echelon {

    class ShaderAsset;

    class ComputeShader {
    public:
        /**
         * @brief Compile a file holding exactly one [shader("compute")] entry point.
         * @return Null on failure; the reason is logged and written to `error`.
         */
        static Ref<ComputeShader> Load(const Ref<Device>& device, const std::filesystem::path& path,
                                       std::string* error = nullptr);

        /** @brief The same, from an asset already imported; `name` is what log lines call it. */
        static Ref<ComputeShader> Create(const Ref<Device>& device, ShaderAsset& asset, const std::string& name,
                                         std::string* error = nullptr);

        /** @brief The name of the resource declared at this binding number; empty if there is none. */
        std::string NameAt(uint32_t binding) const;

        // ---- Bind by name. False (see GetError) if the name or kind of resource does not fit. ----

        /** @brief A constant buffer needs UniformBuffer usage, anything else StorageBuffer. */
        bool SetBuffer(const std::string& name, const Ref<Buffer>& buffer);
        bool SetTexture(const std::string& name, const Ref<Texture>& texture, const Ref<Sampler>& sampler);
        bool SetStorageTexture(const std::string& name, const Ref<Texture>& texture, uint32_t mipLevel = 0);

        /**
         * @brief Run now. Results are visible to whatever reads them next.
         * @return False, without dispatching, for a group count of 0 or while anything is unbound.
         */
        bool Dispatch(uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1);

        /** @brief The same, recorded into a command buffer the caller has begun. */
        bool Dispatch(CommandBuffer& cmd, uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1);

        const std::string& GetError() const { return m_Error; }

    private:
        struct Slot {
            uint32_t         Binding   = 0;
            bool             Uniform   = false;   ///< constant buffer; else see Kind
            ResourceKind     Kind      = ResourceKind::StorageBuffer;
            SamplerDimension Dimension = SamplerDimension::Texture2D;
            uint32_t         Size      = 0;       ///< bytes a constant buffer needs
            bool             Bound     = false;
        };

        ComputeShader() = default;

        Slot* Find(const std::string& name);
        Slot* FindTexture(const std::string& name, ResourceKind kind, const Ref<Texture>& texture);
        bool  Fail(const std::string& message);

        Ref<Device>          m_Device;
        Ref<ComputePipeline> m_Pipeline;
        Ref<DescriptorSet>   m_Set;
        std::string          m_Name;
        std::string          m_Error;
        std::unordered_set<std::string> m_Logged;   ///< failures repeat every frame; each is logged once
        std::unordered_map<std::string, Slot> m_Slots;
    };

} // namespace Echelon
