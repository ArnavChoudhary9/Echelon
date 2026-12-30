#include "RayRenderer.hpp"

#include "RendererBase/RendererLog.hpp"
#include "Echelon/GraphicsAPI/Buffer.hpp"
#include "Echelon/GraphicsAPI/Pipeline.hpp"
#include "Echelon/GraphicsAPI/Shader.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/GraphicsAPI/RenderPass.hpp"
#include "Echelon/GraphicsAPI/Framebuffer.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/GraphicsAPI/CommandBuffer.hpp"
#include "Echelon/GraphicsAPI/DescriptorSet.hpp"

#include "Echelon/ECS/Components.hpp"
#include "ABI/RayConstants.hpp"                   // renderer-owned shader ABI (CPU mirrors)

#define GLM_ENABLE_EXPERIMENTAL
#include "glm/gtc/matrix_transform.hpp"          // lookAt / ortho / perspective

#include <algorithm>

namespace Echelon {

    RayRenderer::~RayRenderer() {
        Shutdown();   // here: the base destructor can no longer reach ReleaseResources()
    }

    void RayRenderer::CreateResources() {
        if (!m_Device) return;

        // Shadow + IBL system UBOs. Seeded with "no casters / IBL off" defaults so a PBR
        // shader renders correctly before the shadow/IBL systems fill them (Phases 5/6).
        BufferDesc shadowDesc;
        shadowDesc.Size      = sizeof(ShadowConstantsCPU);
        shadowDesc.Usage     = BufferUsage::UniformBuffer;
        shadowDesc.Memory    = MemoryUsage::CPUToGPU;
        shadowDesc.DebugName = "Ray_ShadowUBO";
        m_ShadowUBO = m_Device->CreateBuffer(shadowDesc);
        { ShadowConstantsCPU sc; m_ShadowUBO->SetData(&sc, sizeof(sc)); }

        BufferDesc shadowPassDesc;
        shadowPassDesc.Size      = sizeof(ShadowPassConstantsCPU);
        shadowPassDesc.Usage     = BufferUsage::UniformBuffer;
        shadowPassDesc.Memory    = MemoryUsage::CPUToGPU;
        shadowPassDesc.DebugName = "Ray_ShadowPassUBO";
        m_ShadowPassUBO = m_Device->CreateBuffer(shadowPassDesc);

        BufferDesc iblDesc;
        iblDesc.Size      = sizeof(IblConstantsCPU);
        iblDesc.Usage     = BufferUsage::UniformBuffer;
        iblDesc.Memory    = MemoryUsage::CPUToGPU;
        iblDesc.DebugName = "Ray_IblUBO";
        m_IblUBO = m_Device->CreateBuffer(iblDesc);
        { IblConstantsCPU ic; m_IblUBO->SetData(&ic, sizeof(ic)); }

        CreateShadowResources();
        PrecomputeIBL();

        m_Inputs.Buffers.insert({
            { "g_Shadows",    m_ShadowUBO     },
            { "g_ShadowPass", m_ShadowPassUBO },
            { "g_Ibl",        m_IblUBO        },
        });
        // Shadow maps are read with the nearest/clamp sampler, IBL maps linear/mip.
        m_Inputs.Textures.insert({
            { "g_ShadowDir",     { m_ShadowDirMap,   m_ShadowSampler } },
            { "g_ShadowSpot",    { m_ShadowSpotMap,  m_ShadowSampler } },
            { "g_ShadowPoint",   { m_ShadowPointMap, m_ShadowSampler } },
            { "g_IrradianceMap", { m_IrradianceMap,  m_LinearSampler } },
            { "g_PrefilterMap",  { m_PrefilterMap,   m_LinearSampler } },
            { "g_BrdfLUT",       { m_BrdfLUT,        m_LinearSampler } },
        });
    }

    void RayRenderer::ReleaseResources() {
        m_ShadowUBO           = nullptr;
        m_ShadowPassUBO       = nullptr;
        m_IblUBO              = nullptr;
        m_ShadowDirMap        = nullptr;
        m_ShadowSpotMap       = nullptr;
        m_ShadowPointMap      = nullptr;
        m_ShadowPointDepth    = nullptr;
        m_EnvCube             = nullptr;
        m_IrradianceMap       = nullptr;
        m_PrefilterMap        = nullptr;
        m_BrdfLUT             = nullptr;
        m_ShadowSampler       = nullptr;
        m_ShadowDepthPass     = nullptr;
        m_ShadowCubePass      = nullptr;
        m_ShadowDirFB         = nullptr;
        m_ShadowSpotFB        = nullptr;
        m_ShadowDepthShader   = nullptr;
        m_ShadowCubeShader    = nullptr;
        m_ShadowDepthPipeline = nullptr;
        m_ShadowCubePipeline  = nullptr;
        for (auto& fb : m_ShadowPointFB) fb = nullptr;
    }

    void RayRenderer::RebuildPipelines() {
        if (m_ShadowDepthShader) m_ShadowDepthPipeline = BuildPipeline(m_ShadowDepthPass, m_ShadowDepthShader, "Ray_ShadowDepthPipeline");
        if (m_ShadowCubeShader)  m_ShadowCubePipeline  = BuildPipeline(m_ShadowCubePass,  m_ShadowCubeShader,  "Ray_ShadowCubePipeline");
    }

    void RayRenderer::BeforePasses() {
        RenderShadowMaps();   // no-op when no light casts shadows
    }

    // ------------------------------------------------------------------
    // Shadow system (renderer-owned; one caster per light type)
    // ------------------------------------------------------------------

    void RayRenderer::CreateShadowResources() {
        if (!m_Device) return;

        // Nearest/clamp sampler for shadow-map reads (manual PCF; no hardware compare).
        SamplerDesc ss;
        ss.MinFilter    = FilterMode::Nearest;
        ss.MagFilter    = FilterMode::Nearest;
        ss.MipMapFilter = FilterMode::Nearest;
        ss.AddressU     = AddressMode::ClampToEdge;
        ss.AddressV     = AddressMode::ClampToEdge;
        ss.AddressW     = AddressMode::ClampToEdge;
        m_ShadowSampler = m_Device->CreateSampler(ss);

        // Depth maps (directional + spot) — sampleable D32F 2D textures.
        TextureDesc dird;
        dird.Type   = TextureType::Depth;
        dird.Format = TextureFormat::D32_FLOAT;
        dird.Usage  = TextureUsage::Sampled | TextureUsage::DepthStencil;
        dird.Width  = dird.Height = m_ShadowRes;
        dird.DebugName = "ShadowDirMap";
        m_ShadowDirMap = m_Device->CreateTexture(dird);
        dird.DebugName = "ShadowSpotMap";
        m_ShadowSpotMap = m_Device->CreateTexture(dird);

        // Point light distance cubemap (R32F) + scratch depth for z-testing each face.
        TextureDesc cubed;
        cubed.Type   = TextureType::TextureCube;
        cubed.Format = TextureFormat::R32_FLOAT;
        cubed.Usage  = TextureUsage::Sampled | TextureUsage::RenderTarget;
        cubed.Width  = cubed.Height = m_PointShadowRes;
        cubed.DebugName = "ShadowPointMap";
        m_ShadowPointMap = m_Device->CreateTexture(cubed);

        TextureDesc pdep;
        pdep.Type   = TextureType::Depth;
        pdep.Format = TextureFormat::D32_FLOAT;
        pdep.Usage  = TextureUsage::DepthStencil;
        pdep.Width  = pdep.Height = m_PointShadowRes;
        pdep.DebugName = "ShadowPointDepth";
        m_ShadowPointDepth = m_Device->CreateTexture(pdep);

        // Render passes.
        RenderPassDesc depthPass;
        depthPass.HasDepthAttachment       = true;
        depthPass.DepthAttachment.Format   = TextureFormat::D32_FLOAT;
        depthPass.DepthAttachment.Load     = LoadOp::Clear;
        depthPass.DepthAttachment.Store    = StoreOp::Store;
        depthPass.DepthAttachment.Clear.Depth = 1.0f;
        depthPass.DebugName = "ShadowDepthPass";
        m_ShadowDepthPass = m_Device->CreateRenderPass(depthPass);

        RenderPassDesc cubePass;
        ColorAttachmentDesc cc;
        cc.Format = TextureFormat::R32_FLOAT;
        cc.Load   = LoadOp::Clear;
        cc.Store  = StoreOp::Store;
        cc.Clear  = ClearColor{ 1.0f, 1.0f, 1.0f, 1.0f };   // cleared "far" = lit
        cubePass.ColorAttachments.push_back(cc);
        cubePass.HasDepthAttachment       = true;
        cubePass.DepthAttachment.Format   = TextureFormat::D32_FLOAT;
        cubePass.DepthAttachment.Load     = LoadOp::Clear;
        cubePass.DepthAttachment.Store    = StoreOp::DontCare;
        cubePass.DepthAttachment.Clear.Depth = 1.0f;
        cubePass.DebugName = "ShadowCubePass";
        m_ShadowCubePass = m_Device->CreateRenderPass(cubePass);

        // Framebuffers.
        FramebufferDesc dfb;
        dfb.Width  = dfb.Height = m_ShadowRes;
        dfb.HasDepthAttachment              = true;
        dfb.DepthAttachment.ExistingTexture = m_ShadowDirMap;
        dfb.DepthAttachment.Format          = TextureFormat::D32_FLOAT;
        dfb.CompatiblePass = m_ShadowDepthPass;
        dfb.DebugName      = "ShadowDirFB";
        m_ShadowDirFB = m_Device->CreateFramebuffer(dfb);

        dfb.DepthAttachment.ExistingTexture = m_ShadowSpotMap;
        dfb.DebugName = "ShadowSpotFB";
        m_ShadowSpotFB = m_Device->CreateFramebuffer(dfb);

        for (uint32_t f = 0; f < 6; ++f) {
            FramebufferDesc cfb;
            cfb.Width = cfb.Height = m_PointShadowRes;
            FramebufferAttachment color;
            color.ExistingTexture = m_ShadowPointMap;
            color.Format          = TextureFormat::R32_FLOAT;
            color.Layer           = f;                         // cube face
            cfb.ColorAttachments.push_back(color);
            cfb.HasDepthAttachment              = true;
            cfb.DepthAttachment.ExistingTexture = m_ShadowPointDepth;
            cfb.DepthAttachment.Format          = TextureFormat::D32_FLOAT;
            cfb.CompatiblePass = m_ShadowCubePass;
            cfb.DebugName      = "ShadowPointFB";
            m_ShadowPointFB[f] = m_Device->CreateFramebuffer(cfb);
        }

        // Depth-only shaders + pipelines (built against the shadow passes).
        m_ShadowDepthShader = LoadShaderAsset("ShadowDepth.slang");
        m_ShadowCubeShader  = LoadShaderAsset("ShadowCube.slang");
        m_ShadowDepthPipeline = BuildPipeline(m_ShadowDepthPass, m_ShadowDepthShader, "Ray_ShadowDepthPipeline");
        m_ShadowCubePipeline  = BuildPipeline(m_ShadowCubePass,  m_ShadowCubeShader,  "Ray_ShadowCubePipeline");
        if (!m_ShadowDepthPipeline) RENDERER_LOG_ERROR("Ray: shadow depth pipeline unavailable (missing ShadowDepth.slang?)");
        if (!m_ShadowCubePipeline)  RENDERER_LOG_ERROR("Ray: shadow cube pipeline unavailable (missing ShadowCube.slang?)");
    }

    void RayRenderer::RenderShadowMaps() {
        ShadowConstantsCPU sc;   // defaults: all caster indices = -1 (no shadows)

        // One caster per light type: the first CastsShadows light of each. Index is into g_Lights.
        struct Caster {
            int       Index = -1;
            glm::vec3 Position{ 0.0f };
            glm::vec3 Direction{ 0.0f, -1.0f, 0.0f };
            float     Range    = 10.0f;
            float     CosOuter = 0.8f;
            float     Bias     = 0.0015f;
        } dirCaster, spotCaster, pointCaster;
        for (size_t i = 0; i < m_SceneLights.size(); ++i) {
            const auto& [light, pos, dir] = m_SceneLights[i];
            if (!light.CastsShadows) continue;
            Caster& caster = light.Type == LightType::Directional ? dirCaster
                           : light.Type == LightType::Spot        ? spotCaster : pointCaster;
            if (caster.Index < 0)
                caster = { static_cast<int>(i), pos, dir, light.Range, light.CosOuter(), light.ShadowBias };
        }

        // Scene bounds (from the draw list) → fit the directional ortho frustum.
        glm::vec3 bmin(1e9f), bmax(-1e9f);
        bool hasGeo = false;
        for (const auto& group : m_RenderGraph.GetPipelineGroups())
            for (const auto& inst : group.Instances)
                for (const auto& batch : inst.Batches)
                    for (const auto& t : batch.Transforms) {
                        const glm::vec3 p = glm::vec3(t[3]);
                        const float r = 0.87f * glm::max(glm::length(glm::vec3(t[0])),
                                              glm::max(glm::length(glm::vec3(t[1])), glm::length(glm::vec3(t[2]))));
                        bmin = glm::min(bmin, p - glm::vec3(r));
                        bmax = glm::max(bmax, p + glm::vec3(r));
                        hasGeo = true;
                    }
        const glm::vec3 center = hasGeo ? (bmin + bmax) * 0.5f : glm::vec3(0.0f);
        float radius = hasGeo ? glm::length(bmax - center) + 1.0f : 15.0f;
        radius = glm::max(radius, 1.0f);

        const float normalBias = 0.05f;

        auto setPass = [&](const glm::mat4& vp, const glm::vec3& pos, float farp) {
            ShadowPassConstantsCPU spc;
            spc.LightViewProj = vp;
            spc.LightPosFar   = glm::vec4(pos, farp);
            if (m_ShadowPassUBO) m_ShadowPassUBO->SetData(&spc, sizeof(spc));
        };
        Viewport vp; vp.X = 0.0f; vp.Y = 0.0f; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;

        // ---- Directional (orthographic) ----
        if (dirCaster.Index >= 0 && m_ShadowDirFB && m_ShadowDepthPipeline) {
            const glm::vec3 dir = glm::normalize(dirCaster.Direction);
            const glm::vec3 up  = (glm::abs(dir.y) > 0.99f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
            const glm::vec3 eye = center - dir * (radius * 2.0f + 1.0f);
            const glm::mat4 view = glm::lookAt(eye, center, up);
            const float ext = radius * 1.15f;
            const glm::mat4 proj = glm::ortho(-ext, ext, -ext, ext, 0.05f, radius * 4.0f + 2.0f);
            const glm::mat4 lvp  = proj * view;
            sc.DirViewProj = lvp;
            sc.DirParams   = glm::vec4(static_cast<float>(dirCaster.Index), dirCaster.Bias, normalBias, 1.0f);

            setPass(lvp, glm::vec3(0.0f), 1.0f);
            vp.Width = vp.Height = static_cast<float>(m_ShadowRes);
            m_CommandBuffer->SetViewport(vp);
            m_CommandBuffer->BeginRenderPass(m_ShadowDepthPass, m_ShadowDirFB);
            DrawOpaqueWith(m_ShadowDepthPipeline);
            m_CommandBuffer->EndRenderPass();
        }

        // ---- Spot (perspective) ----
        if (spotCaster.Index >= 0 && m_ShadowSpotFB && m_ShadowDepthPipeline) {
            const glm::vec3 pos = spotCaster.Position;
            const glm::vec3 dir = glm::normalize(spotCaster.Direction);
            const glm::vec3 up  = (glm::abs(dir.y) > 0.99f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
            const float outerHalf = glm::acos(glm::clamp(spotCaster.CosOuter, -1.0f, 1.0f));
            const float fov  = glm::min(glm::radians(179.0f), 2.0f * outerHalf * 1.1f);
            const float farp = glm::max(spotCaster.Range, 1.0f);
            const glm::mat4 view = glm::lookAt(pos, pos + dir, up);
            const glm::mat4 proj = glm::perspective(fov, 1.0f, 0.05f, farp);
            const glm::mat4 lvp  = proj * view;
            sc.SpotViewProj = lvp;
            sc.SpotParams   = glm::vec4(static_cast<float>(spotCaster.Index), spotCaster.Bias, normalBias, 1.0f);

            setPass(lvp, glm::vec3(0.0f), 1.0f);
            vp.Width = vp.Height = static_cast<float>(m_ShadowRes);
            m_CommandBuffer->SetViewport(vp);
            m_CommandBuffer->BeginRenderPass(m_ShadowDepthPass, m_ShadowSpotFB);
            DrawOpaqueWith(m_ShadowDepthPipeline);
            m_CommandBuffer->EndRenderPass();
        }

        // ---- Point (depth cubemap, 6 faces) ----
        if (pointCaster.Index >= 0 && m_ShadowCubePipeline) {
            const glm::vec3 pos  = pointCaster.Position;
            const float     farp = glm::max(pointCaster.Range, 1.0f);
            const glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, 0.05f, farp);
            const glm::vec3 dirs[6] = { { 1,0,0 }, { -1,0,0 }, { 0,1,0 }, { 0,-1,0 }, { 0,0,1 }, { 0,0,-1 } };
            const glm::vec3 ups[6]  = { { 0,-1,0 }, { 0,-1,0 }, { 0,0,1 }, { 0,0,-1 }, { 0,-1,0 }, { 0,-1,0 } };
            sc.PointPosIndex = glm::vec4(pos, static_cast<float>(pointCaster.Index));
            sc.PointParams   = glm::vec4(farp, glm::max(pointCaster.Bias, 0.05f), 1.0f, 0.0f);

            vp.Width = vp.Height = static_cast<float>(m_PointShadowRes);
            for (uint32_t f = 0; f < 6; ++f) {
                if (!m_ShadowPointFB[f]) continue;
                const glm::mat4 lvp = proj * glm::lookAt(pos, pos + dirs[f], ups[f]);
                setPass(lvp, pos, farp);
                m_CommandBuffer->SetViewport(vp);
                m_CommandBuffer->BeginRenderPass(m_ShadowCubePass, m_ShadowPointFB[f]);
                DrawOpaqueWith(m_ShadowCubePipeline);
                m_CommandBuffer->EndRenderPass();
            }
        }

        sc.MapParams = glm::vec4(1.0f / static_cast<float>(m_ShadowRes),
                                 1.0f / static_cast<float>(m_ShadowRes),
                                 1.0f / static_cast<float>(m_PointShadowRes),
                                 SceneDrawsToOutput() ? 1.0f : 0.0f);   // set each frame: previews swap the graph
        if (m_ShadowUBO) m_ShadowUBO->SetData(&sc, sizeof(sc));
    }

    // ------------------------------------------------------------------
    // IBL precompute (procedural sky → env cube → irradiance + prefilter + BRDF LUT)
    // Runs once at init. On any failure IBL stays disabled (PBR falls back to constant
    // ambient), so a broken precompute never breaks the main render.
    // ------------------------------------------------------------------
    void RayRenderer::PrecomputeIBL() {
        if (!m_Device || !m_CommandBuffer) return;

        constexpr uint32_t envSize = 128, irrSize = 32, preSize = 128, lutSize = 512;
        constexpr uint32_t preMips = 5;

        auto makeCube = [&](uint32_t size, uint32_t mips, const char* dbg) {
            TextureDesc d;
            d.Type   = TextureType::TextureCube;
            d.Format = TextureFormat::RGBA16_FLOAT;
            d.Usage  = TextureUsage::Sampled | TextureUsage::RenderTarget;
            d.Width  = d.Height = size;
            d.MipLevels = mips;
            d.DebugName = dbg;
            return m_Device->CreateTexture(d);
        };
        m_EnvCube       = makeCube(envSize, 1, "IblEnvCube");
        m_IrradianceMap = makeCube(irrSize, 1, "IblIrradiance");
        m_PrefilterMap  = makeCube(preSize, preMips, "IblPrefilter");

        TextureDesc lutd;
        lutd.Type   = TextureType::Texture2D;
        lutd.Format = TextureFormat::RG16_FLOAT;
        lutd.Usage  = TextureUsage::Sampled | TextureUsage::RenderTarget;
        lutd.Width  = lutd.Height = lutSize;
        lutd.DebugName = "IblBrdfLUT";
        m_BrdfLUT = m_Device->CreateTexture(lutd);

        RenderPassDesc cubePassDesc;
        { ColorAttachmentDesc c; c.Format = TextureFormat::RGBA16_FLOAT; c.Load = LoadOp::DontCare; c.Store = StoreOp::Store; cubePassDesc.ColorAttachments.push_back(c); }
        cubePassDesc.DebugName = "IblCubePass";
        auto iblCubePass = m_Device->CreateRenderPass(cubePassDesc);

        RenderPassDesc lutPassDesc;
        { ColorAttachmentDesc c; c.Format = TextureFormat::RG16_FLOAT; c.Load = LoadOp::DontCare; c.Store = StoreOp::Store; lutPassDesc.ColorAttachments.push_back(c); }
        lutPassDesc.DebugName = "IblLutPass";
        auto iblLutPass = m_Device->CreateRenderPass(lutPassDesc);

        BufferDesc gd;
        gd.Size = sizeof(IblGenParamsCPU);
        gd.Usage = BufferUsage::UniformBuffer;
        gd.Memory = MemoryUsage::CPUToGPU;
        gd.DebugName = "IblGenUBO";
        auto genUBO = m_Device->CreateBuffer(gd);

        auto skySh = LoadShaderAsset("Sky.slang");
        auto irrSh = LoadShaderAsset("IrradianceConv.slang");
        auto preSh = LoadShaderAsset("Prefilter.slang");
        auto lutSh = LoadShaderAsset("BrdfLUT.slang");
        auto skyPipe = BuildFullscreenPipeline(iblCubePass, skySh, "Ray_IblSky");
        auto irrPipe = BuildFullscreenPipeline(iblCubePass, irrSh, "Ray_IblIrr");
        auto prePipe = BuildFullscreenPipeline(iblCubePass, preSh, "Ray_IblPre");
        auto lutPipe = BuildFullscreenPipeline(iblLutPass, lutSh, "Ray_IblLut");
        if (!skyPipe || !irrPipe || !prePipe || !lutPipe) {
            RENDERER_LOG_ERROR("Ray: IBL shaders unavailable — IBL disabled (constant ambient fallback)");
            return;
        }

        // Cube-face basis (GL cubemap texel→direction convention).
        struct Face { glm::vec4 ma, sc, tc; };
        const Face faces[6] = {
            { { 1, 0, 0, 0 }, {  0, 0, -1, 0 }, { 0, -1,  0, 0 } }, // +X
            { { -1, 0, 0, 0 }, { 0, 0,  1, 0 }, { 0, -1,  0, 0 } }, // -X
            { { 0, 1, 0, 0 }, {  1, 0,  0, 0 }, { 0,  0,  1, 0 } }, // +Y
            { { 0, -1, 0, 0 }, { 1, 0,  0, 0 }, { 0,  0, -1, 0 } }, // -Y
            { { 0, 0, 1, 0 }, {  1, 0,  0, 0 }, { 0, -1,  0, 0 } }, // +Z
            { { 0, 0, -1, 0 }, { -1, 0, 0, 0 }, { 0, -1,  0, 0 } }, // -Z
        };
        // IBL is built once, before any scene is seen, so the sky's sun is fixed.
        const glm::vec3 sunDir = glm::normalize(glm::vec3(0.3f, 0.8f, 0.4f));

        auto bindGen = [&](const Ref<Pipeline>& pipe, const Ref<Texture>& env) {
            const ShaderReflection& refl = pipe->GetShader()->GetReflection();
            auto set = m_Device->AllocateDescriptorSet(m_FullscreenLayout);
            uint32_t b = 0;
            if (FindUBOBinding(refl, "g_IblGen", b))    set->SetBuffer(b, genUBO);
            if (env && FindSamplerBinding(refl, "g_EnvCube", b)) set->SetTexture(b, env, m_LinearSampler);
            set->Update();
            m_CommandBuffer->BindDescriptorSet(set, 0);
        };

        Viewport vp; vp.X = 0.0f; vp.Y = 0.0f; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;

        auto renderCube = [&](const Ref<Texture>& target, uint32_t size, uint32_t mip,
                              const Ref<Pipeline>& pipe, const Ref<Texture>& env, float roughness) {
            for (uint32_t f = 0; f < 6; ++f) {
                IblGenParamsCPU g;
                g.MaAxis = faces[f].ma; g.ScVec = faces[f].sc; g.TcVec = faces[f].tc;
                g.Params = glm::vec4(roughness, static_cast<float>(preMips), 0.0f, 0.0f);
                g.Sun    = glm::vec4(sunDir, 6.0f);
                genUBO->SetData(&g, sizeof(g));

                FramebufferDesc fb;
                fb.Width = fb.Height = size;
                FramebufferAttachment att;
                att.ExistingTexture = target;
                att.Format   = TextureFormat::RGBA16_FLOAT;
                att.Layer    = f;
                att.MipLevel = mip;
                fb.ColorAttachments.push_back(att);
                fb.CompatiblePass = iblCubePass;
                auto fbo = m_Device->CreateFramebuffer(fb);
                if (!fbo) continue;   // null would be the window

                vp.Width = vp.Height = static_cast<float>(size);
                m_CommandBuffer->SetViewport(vp);
                m_CommandBuffer->BeginRenderPass(iblCubePass, fbo);
                m_CommandBuffer->BindPipeline(pipe);
                bindGen(pipe, env);
                m_CommandBuffer->BindVertexBuffer(m_FullscreenVBO);
                m_CommandBuffer->Draw(3, 1, 0, 0);
                m_CommandBuffer->EndRenderPass();
            }
        };

        // 1) Environment cube from the procedural sky.
        renderCube(m_EnvCube, envSize, 0, skyPipe, nullptr, 0.0f);
        // 2) Diffuse irradiance from the env cube.
        renderCube(m_IrradianceMap, irrSize, 0, irrPipe, m_EnvCube, 0.0f);
        // 3) Prefiltered specular per roughness mip.
        for (uint32_t mip = 0; mip < preMips; ++mip) {
            uint32_t msize = std::max(1u, preSize >> mip);
            float rough = (preMips > 1) ? static_cast<float>(mip) / static_cast<float>(preMips - 1) : 0.0f;
            renderCube(m_PrefilterMap, msize, mip, prePipe, m_EnvCube, rough);
        }
        // 4) BRDF LUT (fullscreen 2D).
        {
            FramebufferDesc fb;
            fb.Width = fb.Height = lutSize;
            FramebufferAttachment att;
            att.ExistingTexture = m_BrdfLUT;
            att.Format = TextureFormat::RG16_FLOAT;
            fb.ColorAttachments.push_back(att);
            fb.CompatiblePass = iblLutPass;
            if (auto fbo = m_Device->CreateFramebuffer(fb)) {
                vp.Width = vp.Height = static_cast<float>(lutSize);
                m_CommandBuffer->SetViewport(vp);
                m_CommandBuffer->BeginRenderPass(iblLutPass, fbo);
                m_CommandBuffer->BindPipeline(lutPipe);
                m_CommandBuffer->BindVertexBuffer(m_FullscreenVBO);
                m_CommandBuffer->Draw(3, 1, 0, 0);
                m_CommandBuffer->EndRenderPass();
            }
        }

        // Enable IBL for PBR.
        IblConstantsCPU ic;
        ic.Params = glm::vec4(static_cast<float>(preMips - 1), 1.0f, 1.0f, 0.0f);
        if (m_IblUBO) m_IblUBO->SetData(&ic, sizeof(ic));

        RENDERER_LOG_INFO("Ray: IBL precomputed (env {} / irr {} / prefilter {} x{} mips / BRDF {})",
                     envSize, irrSize, preSize, preMips, lutSize);
    }

    // ------------------------------------------------------------------
    // Queries
    // ------------------------------------------------------------------

    RendererInfo RayRenderer::GetInfo() const {
        return RendererInfo{
            .Name    = "Ray PBR Renderer",
            .Version = "0.2.0",
            .Author  = "Echelon"
        };
    }

} // namespace Echelon
