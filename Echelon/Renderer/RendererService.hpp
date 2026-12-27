#pragma once

/**
 * @file RendererService.hpp
 * @brief Global renderer service — owns the one renderer of this run and the picture it draws.
 *
 * The engine loads a renderer plugin (chosen at build time — see
 * ECHELON_DEFAULT_RENDERER / the premake `--renderers` option) during
 * Application startup and exposes it here through a singleton. User code never
 * touches a RendererLoader directly; it goes through `Renderer::Get()`.
 *
 * Design:
 *  - The class is `Renderer` (a singleton) even though the file is named
 *    RendererService.hpp — the file name only avoids a clash with the umbrella
 *    header Renderer/Renderer.hpp.
 *  - One renderer per run, chosen at startup. If the plugin cannot be used, a built-in
 *    virtual renderer takes its place: it draws nothing, and GetProblem() says why.
 *  - The service owns the output texture that renderers fill. Its size is the size they
 *    draw at; the app loop copies it onto the window (see SetWindowOutput).
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"
#include "Echelon/Renderer/RendererLoader.hpp"

#include <cstdint>
#include <string>

namespace Echelon {

    class Window; // fwd — implementation pulls in Platform/Window.hpp

    /**
     * @brief The renderer of this run (singleton).
     */
    class Renderer {
    public:
        /** @brief Access the singleton instance. */
        static Renderer& Get();

        // ---- Engine-internal lifecycle (called by Application) ----

        /**
         * @brief Load a renderer plugin and initialise it with the engine's device
         *        (see GraphicsAPI::Init, which must have run). If that fails, the
         *        virtual renderer is used and GetProblem() says why.
         * @param window The platform window (provides the first output size).
         * @param name   Library base name of the plugin, e.g. "Ray".
         */
        void Init(Window& window, const std::string& name);

        /** @brief Shut the renderer down and release the output. Does nothing before Init(). */
        void Shutdown();

        // ---- The renderer ----

        /** @brief The plugin or the virtual renderer. Null only before Init() and after Shutdown(). */
        RendererAPI* GetActive() const { return m_Active; }

        /** @brief Convenience: forward directly to the active renderer. */
        RendererAPI* operator->() const { return m_Active; }

        /** @brief Why no plugin is running, as text for the user. Empty when one is. */
        const std::string& GetProblem() const { return m_Problem; }

        // ---- Rendering (used by user code each frame) ----

        /** @brief Resolve a scene's assets and draw it into the output texture. Only resolves before Init(). */
        void Render(const Ref<Scene>& scene, const RenderView& view);

        /** @brief The picture of the last Render(); black after a resize. Null before Init(). */
        Ref<Texture> GetOutput() const { return m_Output; }

        /** @brief Resize the output texture, which replaces it. A size of 0 is ignored. */
        void OnResize(uint32_t width, uint32_t height);

        /**
         * @brief Whether the app loop copies the output onto the window (default: yes).
         *        Turn it off to show GetOutput() yourself, e.g. in a UI panel. The window is
         *        cleared after OnUpdate either way.
         */
        void SetWindowOutput(bool enabled) { m_WindowOutput = enabled; }
        bool IsWindowOutput() const { return m_WindowOutput; }

    private:
        Renderer() = default;
        ~Renderer() = default;

        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        RendererLoader     m_Loader;             ///< owns the plugin's instance
        Scope<RendererAPI> m_Virtual;            ///< set when no plugin could be used
        RendererAPI*       m_Active = nullptr;   ///< one of the two above
        std::string        m_Problem;

        Ref<Texture> m_Output;
        bool         m_WindowOutput = true;
    };

} // namespace Echelon
