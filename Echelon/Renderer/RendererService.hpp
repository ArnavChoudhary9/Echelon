#pragma once

/**
 * @file RendererService.hpp
 * @brief Global renderer service — owns every loaded renderer plugin and the
 *        currently-active one, and supports on-the-fly hot-swapping.
 *
 * The engine loads a default renderer (chosen at build time — see
 * ECHELON_DEFAULT_RENDERER / the premake `--renderers` option) during
 * Application startup and exposes it here through a singleton. User code never
 * touches a RendererLoader directly; it goes through `Renderer::Get()`.
 *
 * Design:
 *  - The class is `Renderer` (a singleton) even though the file is named
 *    RendererService.hpp — the file name only avoids a clash with the umbrella
 *    header Renderer/Renderer.hpp.
 *  - A registry maps a logical name → RendererLoader (which owns the
 *    RendererAPI instance created by the plugin's CreateRenderer).
 *  - "Loaded" (dlopen'd, instance created) is distinct from "active"
 *    (its Init() has run and it owns the live GL resources). Because the
 *    renderers share the engine's one device and output, only ONE
 *    renderer is ever initialised at a time. Swapping = Shutdown old →
 *    Init new → notify listeners.
 *  - The service owns the output texture that renderers fill. Its size is the size they
 *    draw at; the app loop copies it onto the window (see SetWindowOutput).
 *  - Change listeners fire on every swap AND immediately on subscription if a
 *    renderer is already active (replay-on-subscribe), so user code can keep
 *    all GPU-resource loading in one place that reruns on each swap.
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"
#include "Echelon/Renderer/RendererLoader.hpp"

#include <string>
#include <vector>
#include <utility>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <unordered_map>

namespace Echelon {

    class Window; // fwd — implementation pulls in Platform/Window.hpp

    /**
     * @brief Invoked whenever the active renderer changes.
     * @param newActive The now-active renderer, or nullptr on shutdown/failure.
     */
    using RendererChangedCallback = std::function<void(RendererAPI* newActive)>;

    /**
     * @brief Global renderer registry + active-renderer manager (singleton).
     */
    class Renderer {
    public:
        /** @brief Access the singleton instance. */
        static Renderer& Get();

        // ---- Engine-internal lifecycle (called by Application) ----

        /**
         * @brief Load the default renderer, initialise it with the engine's device
         *        (see GraphicsAPI::Init, which must have run), and make it active.
         * @param window       The platform window (provides the first output size).
         * @param defaultName  Logical name / library base name of the default
         *                     renderer (renderer-agnostic; e.g. "Ray").
         * @return true if the default renderer was loaded and activated.
         */
        bool Init(Window& window, const std::string& defaultName);

        /**
         * @brief Shut down the active renderer and unload every loaded plugin.
         *        Fires the change callback with nullptr.
         */
        void Shutdown();

        // ---- Loading / unloading (does NOT initialise GL) ----

        /**
         * @brief dlopen a renderer library and instantiate it (no Init yet).
         * @param name Logical registry key.
         * @param path Library path. If empty, the base name `name` is resolved
         *             to a platform library next to the executable
         *             (lib<name>.so / <name>.dll / lib<name>.dylib).
         * @return true if the library loaded and the instance was created.
         */
        bool LoadRenderer(const std::string& name,
                          const fs::path& path = {});

        /**
         * @brief Destroy an instance. Its library stays mapped until the process exits.
         *        Refuses to unload the currently-active renderer.
         */
        void UnloadRenderer(const std::string& name);

        // ---- Active-renderer selection (hot swap) ----

        /**
         * @brief Make a loaded renderer active: shut down the current active
         *        one, initialise the target, then notify
         *        listeners. Must already be LoadRenderer()'d.
         * @return true iff the requested renderer became active. On failure it may
         *         fall back to a previously-working renderer (which stays active) or
         *         leave none active — query GetActive()/HasActive() to tell which.
         */
        bool SetActive(const std::string& name);

        /** @brief The active renderer, or nullptr if none. */
        RendererAPI* GetActive() const { return m_Active; }

        /** @brief Convenience: forward directly to the active renderer. */
        RendererAPI* operator->() const { return m_Active; }

        /** @brief Whether a renderer is currently active. */
        bool HasActive() const { return m_Active != nullptr; }

        /** @brief Name of the active renderer (empty if none). */
        const std::string& GetActiveName() const { return m_ActiveName; }

        // ---- Introspection ----

        /** @brief Whether a renderer with this name is loaded. */
        bool IsLoaded(const std::string& name) const;

        /** @brief Names of all loaded renderers. */
        std::vector<std::string> List() const;

        /** @brief Plugin-reported info for a loaded renderer (empty if absent). */
        RendererInfo GetInfo(const std::string& name) const;

        // ---- Rendering (used by user code each frame) ----

        /** @brief Draw a scene into the output texture. Does nothing without a renderer or a scene. */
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

        // ---- Change notification ----

        /**
         * @brief Register a callback fired when the active renderer changes.
         *
         * If a renderer is already active, @p cb is invoked immediately with it
         * (replay-on-subscribe) — this is what delivers the "startup" fire to
         * listeners that subscribe after Init().
         * @return An id usable with RemoveChangeListener.
         */
        uint32_t AddChangeListener(RendererChangedCallback cb);

        /** @brief Remove a previously registered change listener. */
        void RemoveChangeListener(uint32_t id);

    private:
        Renderer() = default;
        ~Renderer();

        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        struct Entry {
            Scope<RendererLoader> Loader;      ///< owns the instance
            RendererInfo          Info;        ///< cached plugin metadata
            bool                  Initialized = false;
        };

        Entry* Find(const std::string& name);
        const Entry* Find(const std::string& name) const;
        void NotifyChanged();

        std::unordered_map<std::string, Entry> m_Renderers;  ///< registry of all loaded libs
        std::string  m_ActiveName;
        RendererAPI* m_Active = nullptr;                      ///< == m_Renderers[m_ActiveName].Loader->Get()

        Ref<Texture> m_Output;
        bool         m_WindowOutput = true;

        std::vector<std::pair<uint32_t, RendererChangedCallback>> m_Listeners;
        uint32_t m_NextListenerId = 1;
    };

} // namespace Echelon
