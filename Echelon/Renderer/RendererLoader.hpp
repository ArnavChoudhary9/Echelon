#pragma once

/**
 * @file RendererLoader.hpp
 * @brief Runtime shared-library loader for a single renderer plugin.
 *
 * This is the low-level, per-library RAII wrapper, used by the engine-facing
 * Renderer service (RendererService.hpp).
 *
 * Best Practices:
 *  - The loader owns the renderer instance; Unload() destroys it. The library
 *    itself stays mapped until the process exits: objects made by plugin code
 *    (shared_ptr deleters, vtables) may outlive the instance.
 *  - The loader never calls Init() or Shutdown(); whoever ran a successful
 *    Init() calls Shutdown() before Unload().
 *  - All calls to the renderer go through Get() which returns a raw
 *    non-owning pointer — the loader manages the object's lifetime.
 *  - A refused library (missing / missing exports / other interface version) leaves
 *    the renderer in a null state; GetError() says why, and the caller reports it.
 *  - The loader is renderer-agnostic: it never assumes a particular plugin
 *    name. Installed renderers are the folders <exe>/Renderers/<name>/ that hold
 *    the platform library (lib<name>.so / <name>.dll / lib<name>.dylib).
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"

#include <string>
#include <vector>
#include <filesystem>

namespace Echelon {

    /**
     * @brief Loads and manages the renderer plugin DLL at runtime.
     *
     * Usage:
     * @code
     *     RendererLoader loader;
     *     if (loader.Load(RendererLoader::ResolveLibraryPath("Ray"))) {
     *         auto* api = loader.Get();
     *         if (api->Init(device)) {
     *             // ... run ...
     *             api->Shutdown();
     *         }
     *     }
     *     loader.Unload();
     * @endcode
     */
    class RendererLoader {
    public:
        RendererLoader() = default;
        ~RendererLoader();

        // Non-copyable, movable
        RendererLoader(const RendererLoader&) = delete;
        RendererLoader& operator=(const RendererLoader&) = delete;
        RendererLoader(RendererLoader&& other) noexcept;
        RendererLoader& operator=(RendererLoader&& other) noexcept;

        /**
         * @brief Load a renderer plugin.
         *
         * Loads the shared library at @p dllPath, checks that it was built for
         * this engine's ECHELON_RENDERER_ABI_VERSION, and instantiates the renderer.
         * Use ResolveLibraryPath("<name>") to build a path from a base name.
         *
         * @param dllPath Absolute (or exe-relative) path of the renderer library.
         * @return true if the renderer was loaded successfully; otherwise see GetError().
         */
        bool Load(const fs::path& dllPath);

        /** @brief Why the last Load() returned false, without the path of the library. */
        const std::string& GetError() const { return m_Error; }

        /**
         * @brief Destroy the renderer instance. The library stays mapped.
         */
        void Unload();

        /**
         * @brief Check whether a renderer is currently loaded.
         */
        bool IsLoaded() const { return m_Renderer != nullptr; }

        /**
         * @brief Get the active renderer instance.
         * @return RendererAPI* Non-owning pointer (null if not loaded).
         */
        RendererAPI* Get() const { return m_Renderer; }

        /**
         * @brief Arrow operator for convenience.
         */
        RendererAPI* operator->() const { return m_Renderer; }

        /**
         * @brief Plugin-reported metadata (valid after a successful Load()).
         */
        const RendererInfo& Info() const { return m_Info; }

        /**
         * @brief The resolved library path this loader loaded from.
         */
        const fs::path& Path() const { return m_Path; }

        /**
         * @brief Directory containing the running executable.
         *
         * Cross-platform: uses /proc/self/exe (Linux), _NSGetExecutablePath
         * (macOS), and GetModuleFileName (Windows).
         */
        static fs::path ExecutableDir();

        /** @brief <exe_dir>/Renderers, one folder per installed renderer. */
        static fs::path RenderersDir();

        /** @brief Names of the installed renderers, sorted. Scanned on every call. */
        static std::vector<std::string> InstalledRenderers();

        /**
         * @brief Turn a renderer base name into its platform library path, e.g. "Ray" ->
         *        <exe_dir>/Renderers/Ray/libRay.so | Ray.dll | libRay.dylib.
         *        The name is not checked: only pass one from InstalledRenderers().
         */
        static fs::path ResolveLibraryPath(const std::string& baseName);

    private:
        using GetABIVersionFn   = uint32_t (*)();
        using CreateRendererFn  = RendererAPI* (*)();
        using DestroyRendererFn = void (*)(RendererAPI*);

        RendererAPI*          m_Renderer  = nullptr;
        DestroyRendererFn     m_DestroyFn = nullptr;
        RendererInfo          m_Info;
        fs::path m_Path;
        std::string           m_Error;
    };

} // namespace Echelon
