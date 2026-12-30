#include "MaterialCache.hpp"

#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Asset/Material/MaterialParam.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/Asset/Texture/TextureAsset.hpp"
#include "Echelon/Asset/Mesh/StandardVertex.hpp"
#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/Pipeline.hpp"
#include "Echelon/GraphicsAPI/RenderPass.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/GraphicsAPI/DescriptorSet.hpp"
#include "RendererLog.hpp"

namespace Echelon {

    // Resolve a shader reference (handle first, then path hint) to a ShaderAsset.
    static Ref<ShaderAsset> ResolveShader(const UUID& handle, const std::string& source, bool logMissing) {
        auto& assets = AssetManager::Get();
        Ref<ShaderAsset> shader = handle.IsNull() ? nullptr : assets.GetAssetAs<ShaderAsset>(handle);
        if (!shader && !source.empty()) {
            UUID h = assets.GetHandle(source, logMissing);
            if (!h.IsNull()) shader = assets.GetAssetAs<ShaderAsset>(h);
        }
        return shader;
    }

    // Resolve a material's texture reference (sampler name → path) to a GPU texture.
    // Returns nullptr on any miss so the caller falls back to the white texture.
    static Ref<Texture> ResolveMaterialTexture(const std::string& samplerName,
                                               const std::string& path) {
        if (path.empty()) return nullptr;
        auto& assets = AssetManager::Get();
        UUID handle = assets.GetHandle(path, false);   // the caller reports a miss
        if (handle.IsNull()) return nullptr;

        auto texAsset = assets.GetAssetAs<TextureAsset>(handle);
        if (!texAsset) {
            RENDERER_LOG_WARN("[RendererMaterial] Texture '{}' for sampler '{}' is not a texture asset.",
                         path, samplerName);
            return nullptr;
        }
        return texAsset->GetGpuTexture();
    }

    void MaterialCache::EnsureFallbacks(const Ref<Device>& device) {
        // 1×1 white fallback so shaders that sample a texture render correctly before
        // real texture assets are assigned.
        if (!m_WhiteTexture) {
            TextureDesc td;
            td.Width = 1; td.Height = 1;
            td.Format = TextureFormat::RGBA8_UNORM;
            td.Usage  = TextureUsage::Sampled;
            td.DebugName = "RendererMaterial_WhiteFallback";
            m_WhiteTexture = device->CreateTexture(td);
            const uint8_t white[4] = { 255, 255, 255, 255 };
            m_WhiteTexture->SetData(white, sizeof(white));
        }
        if (!m_DefaultSampler) {
            SamplerDesc sd;   // defaults: Linear, Repeat
            m_DefaultSampler = device->CreateSampler(sd);
        }
    }

    Ref<Pipeline> MaterialCache::GetOrBuildPipeline(const MaterialTemplate* tmpl, bool transparent,
                                                       const Ref<ShaderAsset>& shader, const Ref<Device>& device,
                                                       const Ref<RenderPass>& scenePass) {
        // Key: template identity + the blend variant (template ptr is ≥2-aligned, so bit 0 is free).
        const uint64_t key = (reinterpret_cast<uint64_t>(tmpl) & ~1ull) | (transparent ? 1ull : 0ull);
        if (auto it = m_Pipelines.find(key); it != m_Pipelines.end())
            return it->second;

        const ShaderReflection& refl = shader->GetReflection();

        // Reflection-driven pipeline; render state from the template. Transparent instances
        // get an alpha-blend variant that does NOT write depth (drawn back-to-front after opaque).
        PipelineDesc pd;
        pd.ShaderProgram          = shader->GetGpuShader();
        pd.Layout                 = StandardVertex::FromReflection(refl);
        pd.Topology               = tmpl->Topology;
        pd.Depth.DepthTestEnable  = tmpl->DepthTest;
        pd.Depth.DepthWriteEnable = transparent ? false : tmpl->DepthWrite;
        pd.Raster.Cull            = tmpl->Cull;
        pd.Raster.Winding         = tmpl->Winding;
        if (transparent) {
            BlendAttachment ba;
            ba.BlendEnable   = true;
            ba.SrcColorBlend = BlendFactor::SrcAlpha;
            ba.DstColorBlend = BlendFactor::OneMinusSrcAlpha;
            ba.ColorBlendOp  = BlendOp::Add;
            ba.SrcAlphaBlend = BlendFactor::One;
            ba.DstAlphaBlend = BlendFactor::OneMinusSrcAlpha;
            ba.AlphaBlendOp  = BlendOp::Add;
            pd.Blend.Attachments.push_back(ba);
        }
        pd.Pass      = scenePass;   // compatible with the scene ("forward") pass
        pd.DebugName = transparent ? "Material_Pipeline(blend)" : "Material_Pipeline";

        auto pipe = device->CreatePipeline(pd);
        m_Pipelines[key] = pipe;
        return pipe;
    }

    const MaterialCache::MaterialGpu&
    MaterialCache::GetOrBuild(const Ref<Material>& mat, const Ref<Device>& device,
                                 const Ref<RenderPass>& scenePass, const ShaderInputs& inputs) {
        InstanceEntry& e = m_Materials[mat.get()];   // default-constructs on first use

        const Ref<MaterialTemplate> tmpl = mat->GetTemplate();
        // Looked up again every time, so a file created later is found; only the message is not repeated.
        const auto fail = [&](const std::string& problem, const std::string& source = "") -> const MaterialGpu& {
            if (m_Reported.insert(problem).second) {
                RENDERER_LOG_ERROR("[RendererMaterial] {}", problem);
                // One that exists but is broken is the AssetManager's to retry.
                if (!source.empty() && AssetManager::Get().GetHandle(source, false).IsNull())
                    m_Missing.push_back(source);
            }
            return e.Gpu;
        };

        if (!tmpl)
            return fail("material could not resolve its template '" + mat->TemplateSource + "'", mat->TemplateSource);
        const std::string unresolved = "template could not resolve its shader '" + tmpl->ShaderSource + "'";
        const Ref<ShaderAsset> shader = ResolveShader(tmpl->ShaderHandle, tmpl->ShaderSource,
                                                      !m_Reported.contains(unresolved));
        if (!shader)
            return fail(unresolved, tmpl->ShaderSource);
        if (!device) return e.Gpu;

        if (!shader->GetGpuShader())
            return fail("shader '" + tmpl->ShaderSource + "' failed to build a GPU program");

        const bool templateChanged = (e.BuiltTemplate != tmpl.get());
        const bool needResources   = templateChanged || (e.BuiltVersion != mat->Version) || !e.Gpu.Base.Set;
        const bool needPipeline    = templateChanged || (e.BuiltTransparent != mat->Transparent) || !e.Gpu.PipelineRef;

        if (needPipeline)
            e.Gpu.PipelineRef = GetOrBuildPipeline(tmpl.get(), mat->Transparent, shader, device, scenePass);

        if (needResources) {
            // Bind real texture assets to reflected samplers by name (white fallback for any
            // sampler without a matching entry in the instance's Textures).
            EnsureFallbacks(device);
            Material* m = mat.get();
            auto resolver = [this, m](const std::string& samplerName) -> Ref<Texture> {
                auto it = m->Textures.find(samplerName);
                if (it == m->Textures.end()) return nullptr;   // → white fallback
                Ref<Texture> texture = ResolveMaterialTexture(samplerName, it->second);
                // Once per material and sampler until it resolves: the Inspector applies a path at every keystroke.
                const std::string key = "texture " + std::to_string(reinterpret_cast<uintptr_t>(m)) + " " + samplerName;
                if (texture) m_Reported.erase(key);
                else if (!it->second.empty() && m_Reported.insert(key).second)
                    RENDERER_LOG_WARN("[RendererMaterial] No texture at '{}' for sampler '{}'", it->second, samplerName);
                return texture;
            };
            e.Gpu.Base = BuildMaterialResources(device, shader->GetReflection(), inputs,
                                                m_WhiteTexture, m_DefaultSampler, resolver);
            PackMaterialResources(e.Gpu.Base,
                [m](const std::string& name) { return m->Resolve(name); });
        }

        e.BuiltTemplate    = tmpl.get();
        e.BuiltVersion     = mat->Version;
        e.BuiltTransparent = mat->Transparent;
        return e.Gpu;
    }

    bool MaterialCache::FoundMissing() {
        return !m_Missing.empty() &&
               !AssetManager::Get().GetHandle(m_Missing[m_NextMissing++ % m_Missing.size()], false).IsNull();
    }

    void MaterialCache::Clear() {
        m_Pipelines.clear();
        m_Materials.clear();
        m_Reported.clear();
        m_Missing.clear();
        m_WhiteTexture   = nullptr;
        m_DefaultSampler = nullptr;
    }

} // namespace Echelon
