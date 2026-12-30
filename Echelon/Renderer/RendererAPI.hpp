#pragma once

/**
 * @file RendererAPI.hpp
 * @brief Pure-virtual renderer interface loaded as a plugin DLL.
 *
 * Best Practices:
 *  - This header is the **contract** between the engine and any renderer
 *    plugin.  Renderer DLLs include this header and implement the interface.
 *  - The engine never links against a specific renderer at compile time.
 *    Instead, the Renderer service dynamically loads the plugin library
 *    (e.g. libRay.so / Ray.dll) at runtime.
 *  - All types exchanged across the DLL boundary are engine types
 *    (Ref, Scope, std::string, glm types) — keep the ABI stable.
 *  - Renderers may maintain internal state (pipeline caches, GPU contexts).
 *    The engine only interacts through this interface.
 *  - One renderer is chosen at startup and used for the whole run. If it cannot be
 *    used, the engine's built-in virtual renderer takes its place.
 *
 * Plugin authors: implement every pure-virtual below and put this in one .cpp,
 * at global scope:
 * @code
 *     ECHELON_EXPORT_RENDERER(MyNamespace::MyRenderer)
 * @endcode
 * Shutdown() is only called after an Init() that returned true; whatever a failed
 * Init() leaves behind is the destructor's job. The library itself is never unmapped.
 */

#include "Echelon/Core/Base.hpp"

#include "entt/entt.hpp"
#include "glm/glm.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace Echelon {

    // Forward declarations — a renderer gets the engine's device, a scene and a texture to
    // fill. How a scene turns into pipelines and passes is its own business.
    class Scene;
    class Device;
    class Texture;
    class Material;

    /**
     * @brief Metadata returned by a renderer plugin so the engine can
     *        identify and log it.
     */
    struct RendererInfo {
        std::string Name;       ///< Human-readable name (e.g. "Ray PBR Renderer")
        std::string Version;    ///< Semantic version (e.g. "1.0.0")
        std::string Author;     ///< Plugin author / organisation
    };

    /** @brief Statistics of the last rendered frame. */
    struct RenderStats {
        uint32_t DrawCalls = 0;
    };

    /** @brief Where a scene is seen from. */
    struct RenderView {
        glm::mat4 View       = glm::mat4(1.0f);
        glm::mat4 Projection = glm::mat4(1.0f);
        /// Background colour. A renderer that defines its own may ignore it.
        glm::vec4 ClearColor = { 0.0f, 0.0f, 0.0f, 1.0f };
    };

    // ================================================================
    // RendererAPI — the plugin interface
    // ================================================================

    /**
     * @brief Abstract renderer interface implemented by plugin DLLs.
     *
     * Only the Renderer service calls Init, Render and Shutdown; apps call
     * Renderer::Get().Render(scene, view). A renderer never sees the window: it fills
     * the texture it is given, and the engine shows that texture.
     */
    class RendererAPI {
    public:
        virtual ~RendererAPI() = default;

        /**
         * @brief One-time initialisation.
         * @param device The engine's GPU device. Release every reference to it in Shutdown().
         * @return true on success.
         */
        virtual bool Init(const Ref<Device>& device) = 0;

        /**
         * @brief Undo Init().  Called once per Init() that returned true; Init() may follow again.
         *        Also release the output texture if Render() kept a reference to it.
         */
        virtual void Shutdown() = 0;

        /**
         * @brief Draw a scene into a texture.
         * @param scene  The scene to draw, never null. Its RuntimeMesh and RuntimeMaterial are already resolved.
         * @param view   Camera matrices and background colour.
         * @param output The texture to fill (RGBA8, usable as colour attachment, storage image and
         *               sampled), never null. Its size is the size to draw at; it may be another
         *               texture next frame. Row 0 is the BOTTOM of the picture.
         */
        virtual void Render(const Ref<Scene>& scene, const RenderView& view,
                            const Ref<Texture>& output) = 0;

        /**
         * @brief Get descriptive information about this renderer.
         */
        virtual RendererInfo GetInfo() const = 0;

        // ---- Optional ----

        /**
         * @brief Which entity does the last rendered picture show at this pixel?
         *
         * May be called at any time between two Render() calls, also while the UI is being built.
         *
         * @param x Pixel column in the output texture.
         * @param y Pixel row in the output texture, counted from the BOTTOM.
         * @return The entity (0 is a valid one), entt::null for the background, or std::nullopt
         *         when there is no answer: picking unsupported, nothing drawn yet, or outside the output.
         */
        virtual std::optional<entt::entity> Pick(uint32_t /*x*/, uint32_t /*y*/) { return std::nullopt; }

        /** @brief Get statistics for the last completed frame. */
        virtual RenderStats GetStats() const { return {}; }

        /**
         * @brief Draw a material on a lit sphere, e.g. for a file browser.
         *
         * May be called at any time between two Render() calls, also while the UI is being built.
         * The viewport's picture, Pick() and GetStats() must be the same after it as before.
         *
         * @param material For this renderer, never null. May be destroyed right after the call.
         * @param output   Square, otherwise like Render()'s. The sphere is centred and its outline
         *                 touches the edges: the caller cuts it out, so the background doesn't matter.
         * @return false if this is unsupported or the material can't be drawn.
         */
        virtual bool RenderMaterialPreview(const Ref<Material>& /*material*/, const Ref<Texture>& /*output*/) { return false; }
    };

} // namespace Echelon

// ====================================================================
// DLL export / import macros for renderer plugins
// ====================================================================

#if defined(_WIN32) || defined(_WIN64)
    #define RENDERER_EXPORT __declspec(dllexport)
    #define RENDERER_IMPORT __declspec(dllimport)
#else
    #define RENDERER_EXPORT __attribute__((visibility("default")))
    #define RENDERER_IMPORT
#endif

// ====================================================================
// Exports expected by the engine
// ====================================================================

// Raise this on ANY change to the interface above: the engine refuses plugins
// built with another number instead of crashing in them.
#define ECHELON_RENDERER_ABI_VERSION 6

// Emits every symbol the engine looks up in a plugin. The class needs a default
// constructor. The version function must exist only in plugins, never in the
// engine library: symbol lookup also searches what a plugin links against.
#define ECHELON_EXPORT_RENDERER(Class)                                                             \
    extern "C" {                                                                                   \
        RENDERER_EXPORT uint32_t GetRendererABIVersion() { return ECHELON_RENDERER_ABI_VERSION; }  \
        RENDERER_EXPORT Echelon::RendererAPI* CreateRenderer() { return new Class(); }             \
        RENDERER_EXPORT void DestroyRenderer(Echelon::RendererAPI* renderer) { delete renderer; }  \
    }
