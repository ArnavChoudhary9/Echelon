#include "BaseRenderer.hpp"

#include "RendererLog.hpp"
#include "Echelon/GraphicsAPI/Buffer.hpp"
#include "Echelon/GraphicsAPI/Pipeline.hpp"
#include "Echelon/GraphicsAPI/Shader.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/GraphicsAPI/RenderPass.hpp"
#include "Echelon/GraphicsAPI/Framebuffer.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/GraphicsAPI/CommandBuffer.hpp"
#include "Echelon/GraphicsAPI/DescriptorSet.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Mesh/StandardVertex.hpp"
#include "Echelon/Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Scene/Scene.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/ECS/Entity.hpp"
#include "Echelon/Renderer/RendererService.hpp"   // GetFile()
#include "ShaderConstants.hpp"

#define GLM_ENABLE_EXPERIMENTAL
#include "glm/gtc/matrix_inverse.hpp"             // inverseTranspose
#include "glm/gtc/matrix_transform.hpp"           // lookAt / perspective

#include <algorithm>
#include <cstring>
#include <utility>

namespace Echelon {

    BaseRenderer::BaseRenderer(std::string logTag) : m_LogTag(std::move(logTag)) {}

    BaseRenderer::~BaseRenderer() {
        Shutdown();
    }

    // ------------------------------------------------------------------
    // Default pass graph — a single "forward" pass that clears + draws the
    // scene straight to the backbuffer. Reproduces the pre-passgraph behaviour
    // exactly; a project may override this with a RenderPipelineAsset.
    // ------------------------------------------------------------------

    static RenderPipelineDesc DefaultForwardDesc() {
        RenderPipelineDesc d;

        ResourceDesc depth;
        depth.Name       = "depth";
        depth.Format     = TextureFormat::D32_FLOAT;
        depth.SizePolicy = ResourceSizePolicy::SwapchainRelative;
        depth.Scale      = 1.0f;
        d.Resources.push_back(depth);

        PassDesc forward;
        forward.Name = "forward";
        forward.Type = PassType::Graphics;

        AttachmentRef color;
        color.Resource   = kBackbufferResource;
        color.Load       = LoadOp::Clear;
        color.Store      = StoreOp::Store;
        color.ColorClear = ClearColor{ 0.1f, 0.1f, 0.12f, 1.0f };
        forward.ColorOutputs.push_back(color);

        AttachmentRef dep;
        dep.Resource = "depth";
        dep.Load     = LoadOp::Clear;
        dep.Store    = StoreOp::DontCare;
        forward.DepthOutput = dep;

        d.Passes.push_back(forward);
        return d;
    }

    // ------------------------------------------------------------------
    // Lifecycle
    // ------------------------------------------------------------------

    bool BaseRenderer::Init(const Ref<Device>& device) {
        INIT_RENDERER_LOGGER(m_LogTag);
        // Shutdown() skips a renderer whose Init failed, so release the logger here then.
        struct LoggerGuard {
            const bool& Initialized;
            ~LoggerGuard() { if (!Initialized) { SHUTDOWN_RENDERER_LOGGER(); } }
        } loggerGuard{ m_Initialized };

        m_Stats = {};

        m_Device = device;
        if (!m_Device) {
            RENDERER_LOG_ERROR("no graphics device");
            return false;
        }

        m_CommandBuffer = m_Device->CreateCommandBuffer();
        if (!m_CommandBuffer) {
            RENDERER_LOG_ERROR("Failed to create command buffer");
            return false;
        }

        // Per-pass-type default handlers (persist across pass-graph recompiles):
        //  - Graphics passes record the scene draw list.
        //  - Fullscreen passes run a post-process (bind shader + inputs, draw a triangle).
        m_PassGraph.SetDefaultCallback(PassType::Graphics,
            [this](CommandBuffer&, const PassContext& ctx) { ExecuteDrawList(ctx); });
        m_PassGraph.SetDefaultCallback(PassType::Fullscreen,
            [this](CommandBuffer& cmd, const PassContext& ctx) { ExecuteFullscreenPass(cmd, ctx); });
        m_PassGraph.SetDefaultCallback(PassType::Compute,
            [this](CommandBuffer& cmd, const PassContext& ctx) { ExecuteComputePass(cmd, ctx); });

        // Compile the pass graph: prefer the project's `.ehpipeline` asset, else the
        // built-in single-pass default. (The project may not be active yet during
        // Init — EnsureUpToDate() resolves the asset lazily on the first frame.)
        if (!TryLoadPipelineAsset()) {
            if (!m_PassGraph.CompileFrom(DefaultForwardDesc(), m_Device)) {
                RENDERER_LOG_ERROR("failed to compile default pass graph");
                return false;
            }
        }
        // If a project was active we made the definitive resolution attempt; only
        // retry lazily (once) when the project becomes active after Init.
        if (Project::GetActive())
            m_PipelineResolved = true;

        CreateDefaultResources();

        m_Initialized = true;
        RENDERER_LOG_INFO("{} initialised", GetInfo().Name);
        return true;
    }

    void BaseRenderer::Shutdown() {
        if (!m_Initialized)
            return;

        // Both hold GPU objects, which must go before the device does.
        m_RenderGraph      = {};
        m_PassGraph        = {};
        m_PreviewScene       = nullptr;
        m_PreviewPassGraph   = {};
        m_PreviewRenderGraph = {};
        m_PipelineResolved = false;
        m_MissingShader.clear();

        ReleaseResources();

        m_SystemSets.clear();
        m_Inputs = {};
        m_SceneLights.clear();
        m_MaterialCache.Clear();
        m_FullscreenSets.clear();
        m_FullscreenPipelines.clear();
        m_ComputeShaders.clear();
        m_OverridePipelines.clear();
        m_FullscreenShaders.clear();
        m_FailedShaders.clear();
        m_FullscreenLayout  = nullptr;
        m_LinearSampler     = nullptr;
        m_FullscreenVBO     = nullptr;
        m_PipelineAsset     = nullptr;
        m_SystemLayout      = nullptr;
        m_FrameUBO          = nullptr;
        m_ObjectUBO         = nullptr;
        m_LightUBO          = nullptr;
        m_IdPass            = nullptr;
        m_IdFB              = nullptr;
        m_IdShader          = nullptr;
        m_IdPipeline        = nullptr;
        m_HasPicture        = false;
        m_FlatPipeline      = nullptr;
        m_FlatShaderAsset   = nullptr;
        m_ErrorPipeline     = nullptr;
        m_ErrorShaderAsset  = nullptr;
        m_CommandBuffer     = nullptr;
        m_Device            = nullptr;
        m_Initialized       = false;

        RENDERER_LOG_INFO("Renderer shut down");   // no virtual calls: ~BaseRenderer runs this
        SHUTDOWN_RENDERER_LOGGER();
    }

    // ------------------------------------------------------------------
    // Resources
    // ------------------------------------------------------------------

    UUID BaseRenderer::ResolveShader(const std::string& name) {
        const fs::path builtin = Renderer::Get().GetFile(fs::path("Shaders") / name);
        std::error_code ec;   // an over-long name must not throw out of Render()
        if (name.rfind("shader:", 0) != 0 && fs::exists(builtin, ec))
            return AssetManager::Get().GetHandle(builtin.string(), false);   // built-in of this renderer
        return AssetManager::Get().GetHandle(name, false);                   // project-relative or "shader:" handle
    }

    Ref<ShaderAsset> BaseRenderer::LoadShaderAsset(const std::string& name) {
        auto& assets = AssetManager::Get();

        // Resolve a shader that a material or `.ehpipeline` pass references. Order:
        //  - built-in renderer shaders ship in this renderer's Shaders/ folder (bare names
        //    like "Flat.slang" / "Error.slang");
        //  - otherwise a PROJECT shader — an explicit "shader:" handle, or a path
        //    resolved against the active project's Assets dir (custom project shaders).
        // The ShaderImporter already puts that folder on Slang's search path, so a
        // project shader can still `import Echelon`.
        // Passes ask every frame, so a failure is logged once. A missing file is looked for again
        // (nothing watches it yet); a broken one is watched, and fixing it bumps the asset epoch.
        const auto failed = m_FailedShaders.find(name);
        if (failed != m_FailedShaders.end() && !failed->second)
            return nullptr;

        const UUID handle = ResolveShader(name);

        if (handle.IsNull()) {
            if (m_FailedShaders.emplace(name, true).second)
                RENDERER_LOG_ERROR("could not resolve shader '{}'", name);
            return nullptr;
        }

        auto shader = assets.GetAssetAs<ShaderAsset>(handle);
        if (!shader || !shader->GetGpuShader()) {   // one without a program is still returned: it can be fixed in place
            RENDERER_LOG_ERROR("shader '{}' failed to load", name);
            m_FailedShaders[name] = false;
        }

        return shader;
    }

    void BaseRenderer::CreateDefaultResources() {
        // Per-draw / per-frame system UBOs (the fixed shader ABI).
        BufferDesc frameDesc;
        frameDesc.Size      = sizeof(FrameConstantsCPU);
        frameDesc.Usage     = BufferUsage::UniformBuffer;
        frameDesc.Memory    = MemoryUsage::CPUToGPU;
        frameDesc.DebugName = "Renderer_FrameUBO";
        m_FrameUBO = m_Device->CreateBuffer(frameDesc);

        BufferDesc objDesc;
        objDesc.Size      = sizeof(ObjectConstantsCPU);
        objDesc.Usage     = BufferUsage::UniformBuffer;
        objDesc.Memory    = MemoryUsage::CPUToGPU;
        objDesc.DebugName = "Renderer_ObjectUBO";
        m_ObjectUBO = m_Device->CreateBuffer(objDesc);

        BufferDesc lightDesc;
        lightDesc.Size      = sizeof(LightConstantsCPU);
        lightDesc.Usage     = BufferUsage::UniformBuffer;
        lightDesc.Memory    = MemoryUsage::CPUToGPU;
        lightDesc.DebugName = "Renderer_LightUBO";
        m_LightUBO = m_Device->CreateBuffer(lightDesc);

        // A generic 3-binding layout (GL ignores layout at bind time; buffers are
        // assigned to the per-shader reflected bindings in BindSystemConstants).
        DescriptorSetLayoutDesc slDesc;
        slDesc.Bindings = {
            { 0, DescriptorType::UniformBuffer, 1, ShaderStage::Vertex },
            { 1, DescriptorType::UniformBuffer, 1, ShaderStage::Vertex },
            { 2, DescriptorType::UniformBuffer, 1, ShaderStage::Fragment },  // g_Lights
        };
        slDesc.DebugName = "Renderer_SystemLayout";
        m_SystemLayout = m_Device->CreateDescriptorSetLayout(slDesc);

        // Linear clamp sampler + a generic 1-sampler layout for fullscreen/post passes.
        // (GL ignores the layout contents; textures bind to reflected sampler bindings.)
        SamplerDesc postSampler;
        postSampler.MinFilter    = FilterMode::Linear;
        postSampler.MagFilter    = FilterMode::Linear;
        postSampler.MipMapFilter = FilterMode::Linear;
        postSampler.AddressU     = AddressMode::ClampToEdge;
        postSampler.AddressV     = AddressMode::ClampToEdge;
        postSampler.AddressW     = AddressMode::ClampToEdge;
        m_LinearSampler = m_Device->CreateSampler(postSampler);

        // Fullscreen-triangle VBO. Position lives at MeshVertex offset 0 with the canonical
        // 32-byte stride, so the reflection-driven pipeline layout (StandardVertex) binds it
        // correctly. Fullscreen passes draw this instead of gl_VertexID — attributeless
        // draws (empty VAO) don't rasterize on NVIDIA GL.
        {
            const float fsTri[] = {
                // position            normal      uv
                -1.0f, -1.0f, 0.0f,   0,0,0,     0.0f, 0.0f,
                 3.0f, -1.0f, 0.0f,   0,0,0,     0.0f, 0.0f,
                -1.0f,  3.0f, 0.0f,   0,0,0,     0.0f, 0.0f,
            };
            BufferDesc vb;
            vb.Size      = sizeof(fsTri);
            vb.Usage     = BufferUsage::VertexBuffer;
            vb.Memory    = MemoryUsage::CPUToGPU;
            vb.DebugName = "Renderer_FullscreenVBO";
            m_FullscreenVBO = m_Device->CreateBuffer(vb);
            m_FullscreenVBO->SetData(fsTri, sizeof(fsTri));
        }

        DescriptorSetLayoutDesc fsLayout;
        fsLayout.Bindings  = { { 0, DescriptorType::CombinedImageSampler, 1, ShaderStage::Fragment } };
        fsLayout.DebugName = "Renderer_FullscreenLayout";
        m_FullscreenLayout = m_Device->CreateDescriptorSetLayout(fsLayout);

        m_FlatShaderAsset  = LoadShaderAsset("Flat.slang");
        m_ErrorShaderAsset = LoadShaderAsset("Error.slang");
        BuildDefaultPipeline();

        CreatePickResources();

        m_Inputs.Buffers = {
            { "g_Frame",  m_FrameUBO  },
            { "g_Object", m_ObjectUBO },
            { "g_Lights", m_LightUBO  },
        };
        CreateResources();

        m_LastAssetEpoch = AssetManager::Get().GetEpoch();
    }

    // Build one reflection-driven pipeline from a shader asset.
    Ref<Pipeline> BaseRenderer::BuildPipeline(const Ref<RenderPass>& pass,
                                              const Ref<ShaderAsset>& shader, const char* name) {
        if (!shader || !shader->GetGpuShader()) return nullptr;
        PipelineDesc pd;
        pd.ShaderProgram = shader->GetGpuShader();
        pd.Topology      = PrimitiveTopology::TriangleList;
        pd.Pass          = pass;
        pd.DebugName     = name;
        // Vertex layout comes entirely from reflection — no hand-written attributes.
        pd.Layout = StandardVertex::FromReflection(shader->GetReflection());
        pd.Depth.DepthTestEnable  = true;
        pd.Depth.DepthWriteEnable = true;
        pd.Raster.Cull            = CullMode::None;
        return m_Device->CreatePipeline(pd);
    }

    // A fullscreen-triangle pipeline (depth off) for offscreen precompute passes.
    Ref<Pipeline> BaseRenderer::BuildFullscreenPipeline(const Ref<RenderPass>& pass,
                                                        const Ref<ShaderAsset>& shader, const char* name) {
        if (!shader || !shader->GetGpuShader()) return nullptr;
        PipelineDesc pd;
        pd.ShaderProgram = shader->GetGpuShader();
        pd.Topology      = PrimitiveTopology::TriangleList;
        pd.Pass          = pass;
        pd.Layout        = StandardVertex::FromReflection(shader->GetReflection());   // the fullscreen triangle's POSITION
        pd.Depth.DepthTestEnable  = false;
        pd.Depth.DepthWriteEnable = false;
        pd.Raster.Cull            = CullMode::None;
        pd.DebugName     = name;
        return m_Device->CreatePipeline(pd);
    }

    void BaseRenderer::BuildDefaultPipeline() {
        const Ref<RenderPass> scenePass = GetScenePass();
        if (!scenePass) {   // no "forward" pass (e.g. an empty pipeline) → no scene draws to build for
            m_FlatPipeline = m_ErrorPipeline = nullptr;
            return;
        }
        m_FlatPipeline  = BuildPipeline(scenePass, m_FlatShaderAsset,  "Renderer_FlatPipeline");
        m_ErrorPipeline = BuildPipeline(scenePass, m_ErrorShaderAsset, "Renderer_ErrorPipeline");
        if (!m_FlatPipeline)  RENDERER_LOG_ERROR("no flat shader — default pipeline not built");
        if (!m_ErrorPipeline) RENDERER_LOG_ERROR("no error shader — pink fallback unavailable");
    }

    // ------------------------------------------------------------------
    // Picking (which entity is at a pixel of the last picture?)
    // ------------------------------------------------------------------

    void BaseRenderer::CreatePickResources() {
        RenderPassDesc pass;
        ColorAttachmentDesc id;
        id.Format = TextureFormat::R32_UINT;
        id.Load   = LoadOp::Clear;
        id.Store  = StoreOp::Store;
        id.Clear  = ClearColor{ 0.0f, 0.0f, 0.0f, 0.0f };   // EntityID.slang writes id + 1
        pass.ColorAttachments.push_back(id);
        pass.HasDepthAttachment          = true;
        pass.DepthAttachment.Format      = TextureFormat::D32_FLOAT;
        pass.DepthAttachment.Load        = LoadOp::Clear;
        pass.DepthAttachment.Store       = StoreOp::DontCare;
        pass.DepthAttachment.Clear.Depth = 1.0f;
        pass.DebugName = "PickIdPass";
        m_IdPass = m_Device->CreateRenderPass(pass);

        m_IdShader   = LoadShaderAsset("EntityID.slang");
        m_IdPipeline = BuildPipeline(m_IdPass, m_IdShader, "Renderer_IdPipeline");
        if (!m_IdPipeline) RENDERER_LOG_ERROR("picking unavailable (missing EntityID.slang?)");
    }

    std::optional<entt::entity> BaseRenderer::Pick(uint32_t x, uint32_t y) {
        // The pass graph still has the last output's size, and g_Frame the last view.
        const uint32_t width = m_PassGraph.GetWidth(), height = m_PassGraph.GetHeight();
        if (!m_HasPicture || !m_IdPipeline || x >= width || y >= height) return std::nullopt;

        if (!m_IdFB || m_IdFB->GetWidth() != width || m_IdFB->GetHeight() != height) {
            FramebufferDesc fb;
            fb.Width  = width;
            fb.Height = height;
            fb.ColorAttachments.push_back({ nullptr, TextureFormat::R32_UINT });
            fb.DepthAttachment    = { nullptr, TextureFormat::D32_FLOAT };
            fb.HasDepthAttachment = true;
            fb.CompatiblePass     = m_IdPass;
            fb.DebugName          = "PickIdFB";
            m_IdFB = m_Device->CreateFramebuffer(fb);
            if (!m_IdFB) return std::nullopt;
        }

        const RenderStats frameStats = m_Stats;   // these draws are not part of the frame

        m_CommandBuffer->Begin();
        m_CommandBuffer->BeginRenderPass(m_IdPass, m_IdFB);
        DrawAllWith(m_IdPipeline);
        m_CommandBuffer->EndRenderPass();
        m_CommandBuffer->End();
        GraphicsAPI::Get()->Submit(m_CommandBuffer);

        m_Stats = frameStats;

        uint32_t id = 0;
        if (!m_IdFB->ReadPixel(0, static_cast<int32_t>(x), static_cast<int32_t>(y), &id, sizeof(id)))
            return std::nullopt;
        return id == 0 ? entt::entity{ entt::null } : static_cast<entt::entity>(id - 1);
    }

    // Build/cache the single pipeline an override-shader Graphics pass draws all
    // geometry with. Built against that pass's RenderPass with depth test on so the
    // front-most surface wins (depth prepass / normals pass / …).
    Ref<Pipeline> BaseRenderer::GetOverridePipeline(const std::string& passName,
                                                   const std::string& shaderName) {
        if (auto it = m_OverridePipelines.find(passName);
            it != m_OverridePipelines.end() && it->second)
            return it->second;
        if (shaderName.empty()) return nullptr;

        auto sit = m_FullscreenShaders.find(shaderName);
        Ref<ShaderAsset> shaderAsset = (sit != m_FullscreenShaders.end()) ? sit->second : nullptr;
        if (!shaderAsset) {
            shaderAsset = LoadShaderAsset(shaderName);
            if (shaderAsset) m_FullscreenShaders[shaderName] = shaderAsset;
        }
        if (!shaderAsset || !shaderAsset->GetGpuShader()) return nullptr;

        auto pipe = BuildPipeline(m_PassGraph.GetRenderPass(passName), shaderAsset,
                                  ("Renderer_Override_" + passName).c_str());
        m_OverridePipelines[passName] = pipe;
        return pipe;
    }

    void BaseRenderer::EnsureUpToDate() {
        // Lazily resolve the project's render pipeline asset — the project may not
        // have been active during Init(). Once resolved, rebuild the scene pipelines
        // against the (possibly different) forward pass.
        if (!m_PipelineResolved && Project::GetActive()) {
            m_PipelineResolved = true;
            if (TryLoadPipelineAsset()) {
                BuildDefaultPipeline();
                m_LastAssetEpoch = AssetManager::Get().GetEpoch();
            }
        }

        const uint64_t epoch = AssetManager::Get().GetEpoch();
        // Creating a missing file bumps no epoch, and the fallback graph never asks for it.
        const bool found = (!m_MissingShader.empty() && !ResolveShader(m_MissingShader).IsNull())
                        || m_MaterialCache.FoundMissing();
        if (epoch == m_LastAssetEpoch && !found)
            return;

        // A shader/material/pipeline hot-reload invalidated GPU
        // programs / the pass graph. Recompile the graph (a hot-reloaded pipeline
        // asset has already updated its description in place; shaders likewise have
        // their new GL programs), and drop stale pipelines and system sets.
        m_FailedShaders.clear();
        m_SystemSets.clear();
        m_MaterialCache.Clear();                                     // material pipelines/sets rebuilt lazily
        m_RenderGraph.Invalidate();                                  // its draws hold the old ones
        m_FullscreenPipelines.clear();                               // rebuilt lazily
        m_ComputeShaders.clear();
        m_OverridePipelines.clear();                                 // rebuilt lazily against new passes
        if (m_PipelineAsset) RecompilePassGraph();
        else                 TryLoadPipelineAsset();                // the file was broken at startup; it may be fixed now
        BuildDefaultPipeline();

        // The picking and the renderer's own pipelines too (their shaders may have new GL programs).
        if (m_IdShader) m_IdPipeline = BuildPipeline(m_IdPass, m_IdShader, "Renderer_IdPipeline");
        RebuildPipelines();

        m_LastAssetEpoch = epoch;
    }

    bool BaseRenderer::TryLoadPipelineAsset() {
        if (!Project::GetActive()) return false;   // no project → keep the built-in default

        // A project without a pipeline file is a valid opt-out, not an error.
        std::error_code ec;
        if (!std::filesystem::exists(Project::GetActive()->GetAssetsDirectory() / m_PipelinePath, ec)) {
            RENDERER_LOG_INFO("no project pipeline asset; using built-in basic pipeline");
            return false;
        }

        auto& assets = AssetManager::Get();
        const UUID handle = assets.GetHandle(m_PipelinePath);
        if (handle.IsNull()) return false;

        auto asset = assets.GetAssetAs<RenderPipelineAsset>(handle);
        if (!asset || !asset->IsValid()) return false;

        m_PipelineAsset = asset;
        RENDERER_LOG_INFO("using render pipeline asset '{}'", m_PipelinePath);
        return RecompilePassGraph();
    }

    bool BaseRenderer::RecompilePassGraph() {
        // Fullscreen/override pipelines are built against per-pass RenderPass objects that
        // a recompile replaces, so drop them (rebuilt lazily against the new passes).
        // The input sets hold the old passes' textures.
        m_FullscreenSets.clear();
        m_FullscreenPipelines.clear();
        m_ComputeShaders.clear();
        m_OverridePipelines.clear();
        m_PreviewPassGraph = {};

        const std::string previous = std::exchange(m_MissingShader, {});
        if (m_PipelineAsset && m_PipelineAsset->IsValid()) {
            // A pipeline written for another renderer names shaders this one doesn't have; drawing
            // only the passes that resolve would leave the picture black. A broken shader still resolves.
            for (const PassDesc& pass : m_PipelineAsset->GetDescription().Passes) {
                if (pass.Shader.empty() || !ResolveShader(pass.Shader).IsNull()) continue;
                m_MissingShader = pass.Shader;
                if (m_MissingShader != previous)
                    RENDERER_LOG_ERROR("render pipeline '{}' names shader '{}', which was not found; "
                                       "drawing with the built-in forward pass", m_PipelinePath, m_MissingShader);
                return m_PassGraph.CompileFrom(DefaultForwardDesc(), m_Device);
            }
            if (m_PassGraph.CompileFrom(m_PipelineAsset->GetDescription(), m_Device)) {
                // No passes at all is the "None" preset: drawing nothing is meant.
                if (!GetScenePass() && !m_PipelineAsset->GetDescription().Passes.empty())
                    RENDERER_LOG_WARN("render pipeline '{}' has no pass named 'forward': no objects are drawn",
                                      m_PipelinePath);
                return true;
            }
            RENDERER_LOG_ERROR("pipeline asset failed to compile; using built-in default");
        }
        return m_PassGraph.CompileFrom(DefaultForwardDesc(), m_Device);
    }

    // ------------------------------------------------------------------
    // System constant binding (resolve g_Frame / g_Object by name per shader)
    // ------------------------------------------------------------------

    void BaseRenderer::BindSystemConstants(const Ref<Pipeline>& pipeline) {
        if (!pipeline) return;
        Ref<Shader> shader = pipeline->GetShader();
        if (!shader) return;

        auto it = m_SystemSets.find(shader.get());
        if (it == m_SystemSets.end()) {
            const ShaderReflection& refl = shader->GetReflection();
            auto set = m_Device->AllocateDescriptorSet(m_SystemLayout);

            // Resolved by name and bound only where the shader references them (Slang
            // strips unused ones, so the lookup fails → skipped).
            uint32_t binding = 0;
            for (const auto& [name, buf] : m_Inputs.Buffers)
                if (buf && FindUBOBinding(refl, name.c_str(), binding))
                    set->SetBuffer(binding, buf);
            for (const auto& [name, input] : m_Inputs.Textures)
                if (input.Image && FindSamplerBinding(refl, name.c_str(), binding))
                    set->SetTexture(binding, input.Image, input.Filter);

            set->Update();
            it = m_SystemSets.emplace(shader.get(), set).first;
        }
        m_CommandBuffer->BindDescriptorSet(it->second, 0);
    }

    // ------------------------------------------------------------------
    // Frame
    // ------------------------------------------------------------------

    void BaseRenderer::Render(const Ref<Scene>& scene, const RenderView& view, const Ref<Texture>& output) {
        m_View  = view;
        m_Stats = {};

        // Passes that write the output get their framebuffers only now, so a pipeline can still turn out
        // to be unusable. Recompiling, in EnsureUpToDate() below, falls back to the built-in pass.
        if (!m_PassGraph.SetOutput(output))
            m_LastAssetEpoch = UINT64_MAX;

        UploadView(view);   // once per frame

        m_CommandBuffer->Begin();

        UploadLights(scene);
        EnsureUpToDate();

        if (const Ref<RenderPass> scenePass = GetScenePass()) {
            m_RenderGraph.Update(scene, m_Device, m_MaterialCache, m_Inputs, GetErrorPipeline(), scenePass);

            // The renderer's own work, outside the pass graph.
            BeforePasses();
        } else {
            // No "forward" pass (e.g. an empty pipeline): empty draw list, no material
            // pipelines and no BeforePasses(); invalidate so a later forward pass rebuilds the list.
            m_RenderGraph.Update(nullptr, m_Device, m_MaterialCache, m_Inputs, nullptr, nullptr);
            m_RenderGraph.Invalidate();
        }

        // Execute the pass graph. Each pass opens its own render pass + framebuffer;
        // the "forward" pass calls back into ExecuteDrawList() to record the draws.
        m_PassGraph.Execute(m_CommandBuffer);

        m_CommandBuffer->End();
        GraphicsAPI::Get()->Submit(m_CommandBuffer);
        m_HasPicture = true;
    }

    // view.ClearColor is unused: the pipeline sets its own.
    void BaseRenderer::UploadView(const RenderView& view) {
        FrameConstantsCPU fc;
        fc.View           = view.View;
        fc.Projection     = view.Projection;
        fc.ViewProjection = view.Projection * view.View;
        fc.CameraPosition = glm::inverse(view.View)[3];
        fc.TimeParams     = glm::vec4(0.0f);
        if (m_FrameUBO) m_FrameUBO->SetData(&fc, sizeof(fc));
    }

    // ------------------------------------------------------------------
    // Material preview: an ordinary Render() of a small scene of its own, through a copy of the
    // project's passes, so it looks the way the material does in the viewport.
    // ------------------------------------------------------------------

    bool BaseRenderer::RenderMaterialPreview(const Ref<Material>& material, const Ref<Texture>& output) {
        if (!m_Initialized || !material || !output) return false;

        EnsureUpToDate();   // before the swap: a pending hot reload is the main graph's

        // Without a pipeline it would be drawn pink; the caller can show something better.
        const Ref<RenderPass> scenePass = GetScenePass();
        if (!scenePass || !m_MaterialCache.GetOrBuild(material, m_Device, scenePass, m_Inputs).PipelineRef) {
            m_MaterialCache.Forget(material.get());
            return false;
        }

        constexpr float kRadius = 0.5f, kDistance = 3.0f;   // the "Sphere" primitive, seen from +Z
        if (!m_PreviewScene) {
            m_PreviewScene = CreateRef<Scene>("Material preview");
            Entity ball = m_PreviewScene->AddEntity("Ball");
            ball.AddComponent<MeshComponent>().RuntimeMesh = AssetManager::Get().GetMesh("Sphere");
            ball.AddComponent<MaterialComponent>();

            const auto addLight = [&](const glm::vec3& rotation, float intensity) {
                Entity entity = m_PreviewScene->AddEntity("Light");
                entity.GetComponent<TransformComponent>().Rotation = rotation;
                auto& light = entity.AddComponent<LightComponent>();
                light.Type         = LightType::Directional;
                light.Intensity    = intensity;
                light.CastsShadows = false;
            };
            addLight({ -40.0f, -40.0f, 0.0f }, 3.0f);   // from the upper left
            addLight({ -10.0f, 120.0f, 0.0f }, 0.6f);   // a weak rim from behind, right
        }
        const auto registry = m_PreviewScene->GetEntityRegistry().lock();
        for (auto&& [entity, component] : registry->view<MaterialComponent>().each()) {
            component.RuntimeMaterial = material;
            component.Invalidate();
        }

        // The angle under which the sphere's outline is seen; a little less, as it is made of flat faces.
        RenderView view;
        view.View       = glm::lookAt(glm::vec3(0.0f, 0.0f, kDistance), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        view.Projection = glm::perspective(2.0f * glm::asin(kRadius / kDistance) * 0.98f, 1.0f, 0.1f, 10.0f);

        if (!m_PreviewPassGraph.IsValid()) m_PreviewPassGraph = m_PassGraph;
        // Gives the copy framebuffers of its own. Render() must not find out that this fails: it would recompile.
        if (!m_PreviewPassGraph.SetOutput(output)) {
            m_PreviewPassGraph = {};
            for (auto&& [entity, component] : registry->view<MaterialComponent>().each())
                component.RuntimeMaterial = nullptr;
            m_MaterialCache.Forget(material.get());
            return false;
        }
        m_PreviewRenderGraph.Invalidate();

        const RenderView  mainView   = m_View;
        const RenderStats mainStats  = m_Stats;
        const bool        hasPicture = m_HasPicture;
        const int         lightCount = std::exchange(m_LastLightCount, 2);   // a change is logged

        std::swap(m_PassGraph, m_PreviewPassGraph);
        std::swap(m_RenderGraph, m_PreviewRenderGraph);
        Render(m_PreviewScene, view, output);
        std::swap(m_PassGraph, m_PreviewPassGraph);
        std::swap(m_RenderGraph, m_PreviewRenderGraph);

        m_View           = mainView;
        m_Stats          = mainStats;
        m_HasPicture     = hasPicture;
        m_LastLightCount = lightCount;
        UploadView(m_View);   // Pick() draws with it

        for (auto&& [entity, component] : registry->view<MaterialComponent>().each())
            component.RuntimeMaterial = nullptr;
        m_MaterialCache.Forget(material.get());
        return true;
    }

    // Gather scene lights into the g_Lights UBO and m_SceneLights (same order). Direction and
    // position come from each light entity's TransformComponent.
    void BaseRenderer::UploadLights(const Ref<Scene>& scene) {
        if (!m_LightUBO) return;

        LightConstantsCPU lc;
        lc.Ambient = glm::vec4(0.03f, 0.03f, 0.03f, 1.0f);

        m_SceneLights.clear();

        if (auto registry = scene->GetEntityRegistry().lock()) {
            int count = 0, enabled = 0;
            auto view = registry->view<LightComponent, TransformComponent>();
            for (auto entity : view) {
                const auto& light = view.get<LightComponent>(entity);
                if (!light.Enabled) continue;   // soft-disabled lights contribute nothing
                if (++enabled > ECHELON_MAX_LIGHTS) continue;
                const auto& tc    = view.get<TransformComponent>(entity);

                // Rotation (euler radians) → forward direction; default facing -Z. This
                // is the light's LOCAL facing (relative to its parent).
                const glm::vec3 euler = glm::radians(tc.Rotation);
                glm::vec3 localDir = glm::normalize(glm::vec3(
                    -glm::sin(euler.y) * glm::cos(euler.x),
                     glm::sin(euler.x),
                    -glm::cos(euler.y) * glm::cos(euler.x)));

                // Hierarchy-aware world placement: TransformComponent is LOCAL, so the
                // light's world position is the world-matrix translation, and its world
                // facing is the parent's world rotation applied to the local forward.
                // Root (unparented) lights are unaffected (parentWorld == identity).
                Entity    lightEntity(entity, scene);
                glm::vec3 pos = glm::vec3(scene->GetWorldTransform(lightEntity)[3]);
                glm::vec3 dir = localDir;
                if (const auto* rel = registry->try_get<RelationshipComponent>(entity);
                        rel && rel->Parent.has_value()) {
                    Entity parentEntity = scene->FindEntityByUUID(*rel->Parent);
                    if (parentEntity) {
                        const glm::vec3 turned = glm::mat3(scene->GetWorldTransform(parentEntity)) * localDir;
                        if (glm::dot(turned, turned) > 0.0f)   // zero-scale parent: keep the local facing, not NaN
                            dir = glm::normalize(turned);
                    }
                }

                GpuLightCPU& g = lc.Lights[count];
                g.Position   = glm::vec4(pos, static_cast<float>(light.Type));
                g.Direction  = glm::vec4(dir, light.Range);
                g.Color      = glm::vec4(light.Color, light.Intensity);
                g.SpotParams = glm::vec4(light.CosInner(), light.CosOuter(), 0.0f, 0.0f);

                m_SceneLights.push_back({ light, pos, dir });
                ++count;
            }
            lc.Count.x = count;

            if (enabled != m_LastLightCount) {
                m_LastLightCount = enabled;
                RENDERER_LOG_INFO("gathered {} light(s) into g_Lights", count);
                if (enabled > count)
                    RENDERER_LOG_WARN("{} lights are enabled; only {} are used", enabled, count);
            }
        }

        m_LightUBO->SetData(&lc, sizeof(lc));
    }

    // Draw the opaque geometry with one pipeline (depth-style passes).
    void BaseRenderer::DrawOpaqueWith(const Ref<Pipeline>& pipeline) {
        if (!pipeline) return;
        m_CommandBuffer->BindPipeline(pipeline);
        BindSystemConstants(pipeline);

        // Transparent draws are left out: they don't write depth. Iterate pipeline groups → instance groups → mesh batches.
        for (const auto& group : m_RenderGraph.GetPipelineGroups()) {
            for (const auto& inst : group.Instances) {
                for (const auto& batch : inst.Batches) {
                    for (const auto& transform : batch.Transforms)
                        DrawMesh(batch.VertexBuffer, batch.IndexBuffer, batch.VertexCount,
                                 batch.IndexCount, transform);
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // Forward scene pass — record the sorted draw list into the currently
    // bound render pass (invoked by the pass graph's "forward" callback).
    // ------------------------------------------------------------------

    void BaseRenderer::ExecuteDrawList(const PassContext& ctx) {
        // Keep the transparent bucket ordered back-to-front for the current camera (cheap
        // per-frame sort of an already-built list; the camera can move without a rebuild).
        const glm::vec3 camPos = glm::vec3(glm::inverse(m_View.View)[3]);
        m_RenderGraph.SortTransparent(camPos);

        // Override-shader pass: one pipeline for all geometry (a generic capability: depth
        // prepass, normals, wireframe…) instead of each entity's material pipeline.
        if (ctx.Pass && !ctx.Pass->Shader.empty()) {
            DrawAllWith(GetOverridePipeline(ctx.Pass->Name, ctx.Pass->Shader));
            return;
        }

        // Normal path (opaque): pipeline + system set bound ONCE per pipeline group; the
        // material descriptor set bound ONCE per instance group; only the per-object
        // transform (g_Object) updates per draw.
        for (const auto& group : m_RenderGraph.GetPipelineGroups()) {
            const auto& pipeline = group.PipelineRef ? group.PipelineRef : GetErrorPipeline();
            if (!pipeline) continue;

            m_CommandBuffer->BindPipeline(pipeline);
            BindSystemConstants(pipeline);   // g_Frame + g_Object at this shader's bindings

            for (const auto& inst : group.Instances) {
                // This instance's material params/textures (null for the default pipeline).
                // Its bindings never collide with the system set (Slang assigns unique ones).
                if (inst.MaterialSet)
                    m_CommandBuffer->BindDescriptorSet(inst.MaterialSet, 1);

                for (const auto& batch : inst.Batches) {
                    for (size_t i = 0; i < batch.Transforms.size(); ++i) {
                        m_CurrentObjectId = (i < batch.EntityIDs.size()) ? batch.EntityIDs[i] : 0u;
                        DrawMesh(batch.VertexBuffer, batch.IndexBuffer, batch.VertexCount,
                                 batch.IndexCount, batch.Transforms[i]);
                    }
                }
            }
        }

        // Transparent bucket: drawn after opaque, back-to-front. Not grouped (depth order
        // wins), so bind pipeline/system + material set as they change along the sorted list.
        Pipeline*      lastPipe = nullptr;
        DescriptorSet* lastSet  = nullptr;
        m_DrawingTransparent = true;
        for (const auto& td : m_RenderGraph.GetTransparentDraws()) {
            const auto& pipeline = td.PipelineRef ? td.PipelineRef : GetErrorPipeline();
            if (!pipeline) continue;

            if (pipeline.get() != lastPipe) {
                m_CommandBuffer->BindPipeline(pipeline);
                BindSystemConstants(pipeline);
                lastPipe  = pipeline.get();
                lastSet   = nullptr;   // a new pipeline needs its set rebound
            }
            if (td.MaterialSet && td.MaterialSet.get() != lastSet) {
                m_CommandBuffer->BindDescriptorSet(td.MaterialSet, 1);
                lastSet = td.MaterialSet.get();
            }

            m_CurrentObjectId = td.EntityID;
            DrawMesh(td.VertexBuffer, td.IndexBuffer, td.VertexCount, td.IndexCount, td.Transform);
        }
        m_DrawingTransparent = false;
    }

    // The shader may read g_Object.ObjectId, which is set per draw.
    void BaseRenderer::DrawAllWith(const Ref<Pipeline>& pipeline) {
        if (!pipeline) return;
        m_CommandBuffer->BindPipeline(pipeline);
        BindSystemConstants(pipeline);

        for (const auto& group : m_RenderGraph.GetPipelineGroups())
            for (const auto& inst : group.Instances)
                for (const auto& batch : inst.Batches)
                    for (size_t i = 0; i < batch.Transforms.size(); ++i) {
                        m_CurrentObjectId = (i < batch.EntityIDs.size()) ? batch.EntityIDs[i] : 0u;
                        DrawMesh(batch.VertexBuffer, batch.IndexBuffer, batch.VertexCount,
                                 batch.IndexCount, batch.Transforms[i]);
                    }

        for (const auto& td : m_RenderGraph.GetTransparentDraws()) {
            m_CurrentObjectId = td.EntityID;
            DrawMesh(td.VertexBuffer, td.IndexBuffer, td.VertexCount, td.IndexCount, td.Transform);
        }
    }

    // ------------------------------------------------------------------
    // Fullscreen / post-process pass — sample the declared input attachments and
    // draw a single fullscreen triangle from m_FullscreenVBO.
    // ------------------------------------------------------------------

    Ref<Pipeline> BaseRenderer::GetFullscreenPipeline(const std::string& passName,
                                                     const std::string& shaderName) {
        if (auto it = m_FullscreenPipelines.find(passName);
            it != m_FullscreenPipelines.end() && it->second)
            return it->second;

        if (shaderName.empty()) {
            if (m_FailedShaders.emplace("pass:" + passName, false).second)
                RENDERER_LOG_ERROR("fullscreen pass '{}' declares no shader", passName);
            return nullptr;
        }

        // Load + cache the post shader asset (ships in Shaders/).
        auto sit = m_FullscreenShaders.find(shaderName);
        Ref<ShaderAsset> shaderAsset = (sit != m_FullscreenShaders.end()) ? sit->second : nullptr;
        if (!shaderAsset) {
            shaderAsset = LoadShaderAsset(shaderName);
            if (shaderAsset) m_FullscreenShaders[shaderName] = shaderAsset;
        }
        if (!shaderAsset || !shaderAsset->GetGpuShader()) return nullptr;

        PipelineDesc pd;
        pd.ShaderProgram = shaderAsset->GetGpuShader();
        pd.Topology      = PrimitiveTopology::TriangleList;
        pd.Pass          = m_PassGraph.GetRenderPass(passName);
        // Fullscreen shaders take POSITION: NVIDIA draws nothing from SV_VertexID and an empty layout.
        pd.Layout        = StandardVertex::FromReflection(shaderAsset->GetReflection());
        pd.Depth.DepthTestEnable  = false;   // always overwrite the target
        pd.Depth.DepthWriteEnable = false;
        pd.Raster.Cull            = CullMode::None;
        pd.DebugName     = "Renderer_Fullscreen_" + passName;

        auto pipe = m_Device->CreatePipeline(pd);
        m_FullscreenPipelines[passName] = pipe;
        return pipe;
    }

    void BaseRenderer::ExecuteFullscreenPass(CommandBuffer& cmd, const PassContext& ctx) {
        const PassDesc& pass = *ctx.Pass;

        Ref<Pipeline> pipe = GetFullscreenPipeline(pass.Name, pass.Shader);
        if (!pipe) return;
        cmd.BindPipeline(pipe);

        // Bind each resolved input at its AUTHORED sampler binding (parallel to
        // ctx.InputTextures). Do NOT pair positionally with reflected sampler order —
        // Slang may reorder samplers by binding, which would misroute textures.
        if (!pass.Inputs.empty() && !ctx.InputTextures.empty()) {
            Ref<DescriptorSet>& set = m_FullscreenSets[pass.Name];
            if (!set) set = m_Device->AllocateDescriptorSet(m_FullscreenLayout);

            const size_t n = std::min(pass.Inputs.size(), ctx.InputTextures.size());
            for (size_t i = 0; i < n; ++i) {
                if (ctx.InputTextures[i])
                    set->SetTexture(pass.Inputs[i].Binding, ctx.InputTextures[i], m_LinearSampler);
            }
            set->Update();
            cmd.BindDescriptorSet(set, 0);
        }

        cmd.BindVertexBuffer(m_FullscreenVBO);   // POSITION-attributed fullscreen triangle
        cmd.Draw(3, 1, 0, 0);
    }

    // ------------------------------------------------------------------
    // Compute pass — each input binds at its authored binding number. Everything the
    // shader declares must be bound, or ComputeShader refuses to run it and says why.
    // ------------------------------------------------------------------

    Ref<ComputeShader> BaseRenderer::GetComputeShader(const std::string& passName,
                                                     const std::string& shaderName) {
        if (auto it = m_ComputeShaders.find(passName); it != m_ComputeShaders.end())
            return it->second;

        if (shaderName.empty()) {
            if (m_FailedShaders.emplace("pass:" + passName, false).second)
                RENDERER_LOG_ERROR("compute pass '{}' declares no shader", passName);
            return nullptr;
        }

        auto sit = m_FullscreenShaders.find(shaderName);
        Ref<ShaderAsset> shaderAsset = (sit != m_FullscreenShaders.end()) ? sit->second : nullptr;
        if (!shaderAsset) {
            shaderAsset = LoadShaderAsset(shaderName);
            if (shaderAsset) m_FullscreenShaders[shaderName] = shaderAsset;
        }
        if (!shaderAsset) return nullptr;   // a missing file is looked for again

        // A refusal is cached too, so it is logged once; a reload clears the cache.
        return m_ComputeShaders[passName] = ComputeShader::Create(
            m_Device, *shaderAsset, shaderName + " (pass '" + passName + "')");
    }

    void BaseRenderer::ExecuteComputePass(CommandBuffer& cmd, const PassContext& ctx) {
        const PassDesc& pass = *ctx.Pass;

        const Ref<ComputeShader> shader = GetComputeShader(pass.Name, pass.Shader);
        if (!shader) return;

        for (size_t i = 0; i < pass.Inputs.size(); ++i) {
            const PassInput& in = pass.Inputs[i];
            const std::string name = shader->NameAt(in.Binding);
            if (name.empty()) continue;   // the shader has no use for it
            // A null texture is passed on: skipping it would leave last frame's bound.
            const Ref<Texture> texture = i < ctx.InputTextures.size() ? ctx.InputTextures[i] : nullptr;
            const bool bound = in.AsStorageImage ? shader->SetStorageTexture(name, texture)
                                                 : shader->SetTexture(name, texture, m_LinearSampler);
            if (!bound) return;
        }

        shader->Dispatch(cmd, std::max(1u, pass.GroupCountX),
                              std::max(1u, pass.GroupCountY),
                              std::max(1u, pass.GroupCountZ));
    }

    void BaseRenderer::DrawMesh(const Ref<Buffer>& vertexBuffer, const Ref<Buffer>& indexBuffer,
                               uint32_t vertexCount, uint32_t indexCount, const glm::mat4& transform) {
        m_Stats.DrawCalls++;

        ObjectConstantsCPU oc;
        oc.Model        = transform;
        oc.NormalMatrix = glm::mat4(glm::inverseTranspose(glm::mat3(transform)));
        oc.ObjectId     = glm::uvec4(m_CurrentObjectId, m_DrawingTransparent ? 1u : 0u, 0u, 0u);
        if (m_ObjectUBO) m_ObjectUBO->SetData(&oc, sizeof(oc));

        m_CommandBuffer->BindVertexBuffer(vertexBuffer);
        if (indexBuffer && indexCount > 0) {
            m_CommandBuffer->BindIndexBuffer(indexBuffer);
            m_CommandBuffer->DrawIndexed(indexCount);
        } else {
            m_CommandBuffer->Draw(vertexCount);
        }
    }

    RenderStats BaseRenderer::GetStats() const {
        return m_Stats;
    }

} // namespace Echelon
