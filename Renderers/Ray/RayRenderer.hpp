#pragma once

/**
 * @file RayRenderer.hpp
 * @brief "Ray" PBR Renderer — the default Echelon renderer plugin (libRay.so / Ray.dll /
 *        libRay.dylib). The base renderer plus PBR shaders, shadow maps and image-based
 *        lighting. The engine reaches it through what ECHELON_EXPORT_RENDERER exports
 *        (see RayExports.cpp).
 */

#include "RendererBase/BaseRenderer.hpp"

namespace Echelon {

    class RayRenderer : public BaseRenderer {
    public:
        RayRenderer() : BaseRenderer("RAY") {}
        ~RayRenderer() override;

        RendererInfo GetInfo() const override;

    private:
        void CreateResources() override;
        void ReleaseResources() override;
        void RebuildPipelines() override;
        void BeforePasses() override;

        /** @brief Create the renderer-owned shadow textures/passes/framebuffers/pipelines (once). */
        void CreateShadowResources();

        /** @brief Render this frame's shadow maps (dir/spot/point) and upload g_Shadows. */
        void RenderShadowMaps();

        /** @brief Precompute IBL (procedural sky → env cube → irradiance + prefilter + BRDF LUT), once. */
        void PrecomputeIBL();

        Ref<Buffer> m_ShadowUBO;      ///< ShadowConstants — light matrices + shadow params (g_Shadows).
        Ref<Buffer> m_ShadowPassUBO;  ///< ShadowPassConstants — per-view light VP for the depth pass (g_ShadowPass).
        Ref<Buffer> m_IblUBO;         ///< IblConstants — IBL params (g_Ibl).

        // ---- Shadow maps + IBL maps (renderer-owned; created lazily, bound by name on the system set) ----
        Ref<Texture> m_ShadowDirMap;     ///< directional depth map (D32F 2D)
        Ref<Texture> m_ShadowSpotMap;    ///< spot depth map (D32F 2D)
        Ref<Texture> m_ShadowPointMap;   ///< point light distance cubemap (R32F cube)
        Ref<Texture> m_ShadowPointDepth; ///< scratch depth for the cube faces (D32F 2D, reused per face)
        Ref<Texture> m_EnvCube;          ///< procedural-sky environment cube (IBL source)
        Ref<Texture> m_IrradianceMap;    ///< diffuse IBL cube
        Ref<Texture> m_PrefilterMap;     ///< specular IBL cube (roughness mips)
        Ref<Texture> m_BrdfLUT;          ///< split-sum BRDF LUT (2D)
        Ref<Sampler> m_ShadowSampler;    ///< nearest/clamp sampler for shadow-map reads

        // Renderer-owned shadow passes/framebuffers/pipelines (outside the .ehpipeline graph,
        // since shadow-caster count is dynamic). Rendered each frame before the pass graph.
        Ref<RenderPass>  m_ShadowDepthPass;      ///< depth-only pass (directional + spot)
        Ref<RenderPass>  m_ShadowCubePass;       ///< R32F distance + depth pass (point faces)
        Ref<Framebuffer> m_ShadowDirFB;
        Ref<Framebuffer> m_ShadowSpotFB;
        Ref<Framebuffer> m_ShadowPointFB[6];     ///< one per cubemap face
        Ref<ShaderAsset> m_ShadowDepthShader;
        Ref<ShaderAsset> m_ShadowCubeShader;
        Ref<Pipeline>    m_ShadowDepthPipeline;
        Ref<Pipeline>    m_ShadowCubePipeline;
        uint32_t         m_ShadowRes      = 2048;   ///< directional/spot map resolution
        uint32_t         m_PointShadowRes = 1024;   ///< point cubemap face resolution
    };

} // namespace Echelon
