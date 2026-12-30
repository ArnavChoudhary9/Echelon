#pragma once

/**
 * @file BaseRenderer.hpp
 * @brief The optional base of a renderer plugin: draw list, material cache, pass graph
 *        (with fullscreen and compute passes), picking and the Base.slang inputs.
 *        A renderer derives from it and overrides only what it does differently.
 */

#include "Echelon/Renderer/RendererAPI.hpp"
#include "RenderGraph.hpp"
#include "RenderPassGraph.hpp"
#include "MaterialCache.hpp"
#include "ShaderInputs.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/GraphicsAPI/Framebuffer.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/Compute/ComputeShader.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace Echelon {

    class RenderPipelineAsset; // fwd — the project's authored pass graph (data)

    class BaseRenderer : public RendererAPI {
    public:
        /** @param logTag  what this renderer's log lines are tagged with */
        explicit BaseRenderer(std::string logTag);
        ~BaseRenderer() override;

        bool Init(const Ref<Device>& device) override;
        void Shutdown() override;
        void Render(const Ref<Scene>& scene, const RenderView& view, const Ref<Texture>& output) override;
        std::optional<entt::entity> Pick(uint32_t x, uint32_t y) override;

        RenderStats  GetStats() const override;
        bool RenderMaterialPreview(const Ref<Material>& material, const Ref<Texture>& output) override;

    protected:
        // ---- Overridable steps. A subclass that overrides ReleaseResources() calls
        // Shutdown() in its own destructor. ----

        /** @brief Create the renderer's own resources and add its ShaderInputs to m_Inputs. */
        virtual void CreateResources() {}
        virtual void ReleaseResources() {}
        /** @brief An asset was hot-reloaded: rebuild the renderer's own pipelines. */
        virtual void RebuildPipelines() {}
        /** @brief Each frame with a "forward" pass, after the draw list and lights, before the
         *         pass graph: per-frame data and work such as extra render targets. */
        virtual void BeforePasses() {}

        /** @brief Load a built-in or project shader asset. */
        Ref<ShaderAsset> LoadShaderAsset(const std::string& name);

        /** @brief A depth-tested mesh pipeline for the shader, compatible with `pass`. */
        Ref<Pipeline> BuildPipeline(const Ref<RenderPass>& pass, const Ref<ShaderAsset>& shader, const char* name);

        /** @brief The same for a fullscreen triangle (m_FullscreenVBO), without depth. */
        Ref<Pipeline> BuildFullscreenPipeline(const Ref<RenderPass>& pass, const Ref<ShaderAsset>& shader, const char* name);

        /** @brief Draw every opaque mesh of the draw list with this one pipeline. */
        void DrawOpaqueWith(const Ref<Pipeline>& pipeline);

        /** @brief What the system set binds by name; material parameters are everything else. */
        ShaderInputs m_Inputs;

        /// The lights gathered into g_Lights, in the same order, with their world placement.
        struct SceneLight {
            LightComponent Light;
            glm::vec3      Position;
            glm::vec3      Direction;
        };
        std::vector<SceneLight> m_SceneLights;

        /** @brief Whether scene shaders write straight to the screen, so must encode sRGB themselves. */
        bool SceneDrawsToOutput() const { return m_PassGraph.DrawsToOutput("forward"); }

        Ref<Device>              m_Device;           ///< the engine's
        Ref<CommandBuffer>       m_CommandBuffer;
        Ref<Sampler>             m_LinearSampler;    ///< clamp+linear sampler for sampling attachments
        Ref<Buffer>              m_FullscreenVBO;    ///< 3-vertex fullscreen triangle (POSITION); attributeless draws don't rasterize on NVIDIA
        Ref<DescriptorSetLayout> m_FullscreenLayout; ///< generic sampled-texture layout (GL ignores contents)
        RenderGraph              m_RenderGraph;      ///< the draw list (caches draw commands across frames)

    private:
        // ---- Internal scene-pipeline accessors (renderer-private; NOT in the contract).
        // How a scene becomes GPU pipelines + which pass it draws into is the renderer's own
        // business — the engine core never sees these. ----
        Ref<Pipeline>   GetErrorPipeline()   const { return m_ErrorPipeline ? m_ErrorPipeline : m_FlatPipeline; }
        Ref<RenderPass> GetScenePass()       const { return m_PassGraph.GetRenderPass("forward"); }

        void CreateDefaultResources();

        /** @brief Build the default (Flat) + error (pink) pipelines from their shaders' reflection. */
        void BuildDefaultPipeline();

        /** @brief Rebuild GPU resources if a shader/material/pipeline was hot-reloaded (epoch bumped). */
        void EnsureUpToDate();

        /** @brief Resolve the project's `.ehpipeline` asset (if any) and compile the pass graph from it. */
        bool TryLoadPipelineAsset();

        /** @brief The asset a pass or material shader name means; null when there is no such file. */
        UUID ResolveShader(const std::string& name);

        /** @brief (Re)compile the pass graph from the pipeline asset, falling back to the built-in default. */
        bool RecompilePassGraph();

        /** @brief Bind g_Frame / g_Object (resolved by name) for the given pipeline's shader. */
        void BindSystemConstants(const Ref<Pipeline>& pipeline);

        /** @brief Write a view into g_Frame. */
        void UploadView(const RenderView& view);

        /** @brief Gather the scene's lights into g_Lights and m_SceneLights. */
        void UploadLights(const Ref<Scene>& scene);

        /** @brief Draw one mesh with the bound pipeline: rewrites g_Object, so each draw has its own transform. */
        void DrawMesh(const Ref<Buffer>& vertexBuffer, const Ref<Buffer>& indexBuffer,
                      uint32_t vertexCount, uint32_t indexCount, const glm::mat4& transform);

        /** @brief Record the sorted draw list into the currently-bound render pass (the graphics-pass handler).
         *  When the pass declares a Shader, all geometry is drawn with that single override pipeline
         *  (e.g. a depth or normals pass) instead of per-material pipelines. */
        void ExecuteDrawList(const PassContext& ctx);

        /** @brief Draw every mesh of the draw list, opaque and transparent, with this one pipeline. */
        void DrawAllWith(const Ref<Pipeline>& pipeline);

        /** @brief Default handler for Fullscreen passes: bind the post pipeline + inputs, draw a fullscreen triangle. */
        void ExecuteFullscreenPass(CommandBuffer& cmd, const PassContext& ctx);

        /** @brief Get/build+cache the post pipeline for a fullscreen pass (compatible with its RenderPass). */
        Ref<Pipeline> GetFullscreenPipeline(const std::string& passName, const std::string& shaderName);

        /** @brief Default handler for Compute passes: bind the declared inputs and dispatch. */
        void ExecuteComputePass(CommandBuffer& cmd, const PassContext& ctx);

        /** @brief Get/build+cache the compute shader of a compute pass; null if it can't be run. */
        Ref<ComputeShader> GetComputeShader(const std::string& passName, const std::string& shaderName);

        /** @brief Create the object-id pass, shader and pipeline used by Pick(). */
        void CreatePickResources();

        /** @brief Get/build+cache the override pipeline a Graphics pass draws all geometry with. */
        Ref<Pipeline> GetOverridePipeline(const std::string& passName, const std::string& shaderName);

        std::string m_LogTag;
        bool        m_Initialized = false;

        RenderView m_View;   ///< of the last picture

        RenderStats m_Stats;

        // ---- Default + error shader assets & pipelines (reflection-driven) ----
        Ref<ShaderAsset> m_FlatShaderAsset;
        Ref<Pipeline>    m_FlatPipeline;
        Ref<ShaderAsset> m_ErrorShaderAsset;  ///< pink "something wrong" shader
        Ref<Pipeline>    m_ErrorPipeline;     ///< renderer's own fallback material

        // ---- System constant buffers (the fixed shader ABI: g_Frame / g_Object / g_Lights) ----
        Ref<Buffer>              m_FrameUBO;    ///< FrameConstants — written once per frame.
        Ref<Buffer>              m_ObjectUBO;   ///< ObjectConstants — rewritten per draw.
        Ref<Buffer>              m_LightUBO;    ///< LightConstants — gathered each frame.
        int                      m_LastLightCount = -1;  ///< diagnostic: log when the gathered light count changes
        Ref<DescriptorSetLayout> m_SystemLayout;

        // ---- Picking: an object-id pass outside the pass graph, drawn only when asked ----
        Ref<RenderPass>  m_IdPass;                  ///< R32_UINT id + depth
        Ref<Framebuffer> m_IdFB;                    ///< created by the first Pick() at the output's size
        Ref<ShaderAsset> m_IdShader;
        Ref<Pipeline>    m_IdPipeline;
        bool             m_HasPicture = false;      ///< something was drawn since Init

        std::unordered_map<std::string, Ref<Pipeline>> m_OverridePipelines; ///< override-shader pipeline per Graphics pass

        // Per-object id written into g_Object.ObjectId for the current draw (generic per-object metadata).
        uint32_t         m_CurrentObjectId = 0;
        bool             m_DrawingTransparent = false;   ///< g_Object.ObjectId.y

        // One system descriptor set per shader — g_Frame/g_Object bindings are
        // assigned per-shader, so a shared set would leave stale bindings that could
        // clobber a material's own binding. Cleared when the asset epoch changes.
        std::unordered_map<Shader*, Ref<DescriptorSet>> m_SystemSets;

        uint64_t m_LastAssetEpoch = 0;   ///< AssetManager epoch at last pipeline (re)build.

        // ---- Material→GPU cache (pipelines + descriptor sets per material/entity).
        // The renderer owns all material GPU state; core Material is pure data.
        // Cleared on asset-epoch change (hot-reload) in EnsureUpToDate. ----
        MaterialCache m_MaterialCache;

        // ---- Multipass pass graph (named passes, attachments, execution order) ----
        RenderPassGraph m_PassGraph;

        // ---- Material previews: swapped with m_PassGraph and m_RenderGraph while one is drawn ----
        Ref<Scene>      m_PreviewScene;       ///< sphere + lights, made by the first preview
        RenderPassGraph m_PreviewPassGraph;   ///< a copy of m_PassGraph; invalid once that is recompiled
        RenderGraph     m_PreviewRenderGraph;

        // ---- Render pipeline asset (project-authored pass graph; hot-reloadable) ----
        Ref<RenderPipelineAsset> m_PipelineAsset;             ///< null → built-in default graph
        bool                     m_PipelineResolved = false;  ///< true once a load has been attempted with an active project
        std::string              m_PipelinePath = "Pipelines/Forward.ehpipeline"; ///< project-relative
        std::string              m_MissingShader;             ///< set while the pipeline is replaced by the default

        // ---- Fullscreen / post-process passes ----
        std::unordered_map<std::string, bool>               m_FailedShaders;       ///< already logged; true: file missing, keep looking
        std::unordered_map<std::string, Ref<ShaderAsset>>   m_FullscreenShaders;   ///< by shader name (fullscreen + compute)
        std::unordered_map<std::string, Ref<Pipeline>>      m_FullscreenPipelines; ///< by pass name
        std::unordered_map<std::string, Ref<DescriptorSet>> m_FullscreenSets;      ///< by pass name
        std::unordered_map<std::string, Ref<ComputeShader>> m_ComputeShaders;      ///< by pass name; null: refused
    };

} // namespace Echelon
