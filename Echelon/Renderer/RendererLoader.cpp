#include "RendererLoader.hpp"
#include "Core/Log.hpp"

#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32) || defined(_WIN64)
    #define WIN32_LEAN_AND_MEAN
    #define NOMINMAX
    #include <windows.h>
#elif defined(__APPLE__)
    #include <dlfcn.h>
    #include <mach-o/dyld.h>
    #include <climits>
#else
    #include <dlfcn.h>
#endif

namespace Echelon {

    // ------------------------------------------------------------------
    // Platform helpers
    // ------------------------------------------------------------------

    fs::path RendererLoader::ExecutableDir() {
#if defined(_WIN32) || defined(_WIN64)
        char buf[MAX_PATH];
        DWORD n = ::GetModuleFileNameA(nullptr, buf, static_cast<DWORD>(sizeof(buf)));
        if (n > 0 && n < sizeof(buf))
            return fs::path(buf).parent_path();
        return fs::current_path();
#elif defined(__APPLE__)
        // _NSGetExecutablePath gives the path of the running executable.
        char buf[PATH_MAX];
        uint32_t size = sizeof(buf);
        if (_NSGetExecutablePath(buf, &size) == 0)
            return fs::canonical(buf).parent_path();
        return fs::current_path();
#else
        // /proc/self/exe is the running binary on Linux.
        return fs::canonical("/proc/self/exe").parent_path();
#endif
    }

    fs::path RendererLoader::ResolveLibraryPath(const std::string& baseName) {
        // Build an absolute path so dlopen treats it as a path (contains '/')
        // and skips the system library search entirely.
#if defined(_WIN32) || defined(_WIN64)
        return ExecutableDir() / (baseName + ".dll");
#elif defined(__APPLE__)
        return ExecutableDir() / ("lib" + baseName + ".dylib");
#else
        return ExecutableDir() / ("lib" + baseName + ".so");
#endif
    }

    static void* PlatformLoadLibrary(const fs::path& path) {
#if defined(_WIN32) || defined(_WIN64)
        return static_cast<void*>(::LoadLibraryA(path.string().c_str()));
#else
        return ::dlopen(path.string().c_str(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
#endif
    }

    /** @brief The system's reason for the last failed PlatformLoadLibrary; call it right after. */
    static std::string PlatformLoadError() {
#if defined(_WIN32) || defined(_WIN64)
        return std::system_category().message(static_cast<int>(::GetLastError()));
#else
        const char* reason = ::dlerror();
        return reason ? reason : "unknown reason";
#endif
    }

    static void PlatformFreeLibrary(void* handle) {
        if (!handle) return;
#if defined(_WIN32) || defined(_WIN64)
        ::FreeLibrary(static_cast<HMODULE>(handle));
#else
        ::dlclose(handle);
#endif
    }

    static void* PlatformGetSymbol(void* handle, const char* name) {
#if defined(_WIN32) || defined(_WIN64)
        return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(handle), name));
#else
        return ::dlsym(handle, name);
#endif
    }

    // ------------------------------------------------------------------
    // Lifecycle
    // ------------------------------------------------------------------

    RendererLoader::~RendererLoader() {
        Unload();
    }

    RendererLoader::RendererLoader(RendererLoader&& other) noexcept
        : m_Renderer(other.m_Renderer),
          m_DestroyFn(other.m_DestroyFn),
          m_Info(std::move(other.m_Info)),
          m_Path(std::move(other.m_Path))
    {
        other.m_Renderer  = nullptr;
        other.m_DestroyFn = nullptr;
    }

    RendererLoader& RendererLoader::operator=(RendererLoader&& other) noexcept {
        if (this != &other) {
            Unload();
            m_Renderer       = other.m_Renderer;
            m_DestroyFn      = other.m_DestroyFn;
            m_Info           = std::move(other.m_Info);
            m_Path           = std::move(other.m_Path);
            other.m_Renderer  = nullptr;
            other.m_DestroyFn = nullptr;
        }
        return *this;
    }

    // ------------------------------------------------------------------
    // Load
    // ------------------------------------------------------------------

    bool RendererLoader::Load(const fs::path& dllPath) {
        // Unload any previously loaded renderer
        Unload();

        ECHELON_LOG_INFO("[RendererLoader] Loading renderer plugin: {}", dllPath.string());

        void* library = PlatformLoadLibrary(dllPath);
        if (!library) {
            const std::string reason = PlatformLoadError();
            ECHELON_LOG_ERROR("[RendererLoader] Failed to load {}: {}", dllPath.string(), reason);
            return false;
        }

        auto versionFn = reinterpret_cast<GetABIVersionFn>(
            PlatformGetSymbol(library, "GetRendererABIVersion"));
        auto createFn = reinterpret_cast<CreateRendererFn>(
            PlatformGetSymbol(library, "CreateRenderer"));
        auto destroyFn = reinterpret_cast<DestroyRendererFn>(
            PlatformGetSymbol(library, "DestroyRenderer"));

        if (!createFn || !destroyFn) {
            ECHELON_LOG_ERROR("[RendererLoader] {} is not a renderer plugin: missing '{}' export",
                              dllPath.string(), createFn ? "DestroyRenderer" : "CreateRenderer");
            PlatformFreeLibrary(library);
            return false;
        }

        // Checked before any plugin object exists: calling into one built against
        // another RendererAPI.hpp would crash.
        if (!versionFn) {
            ECHELON_LOG_ERROR("[RendererLoader] {} was built for an older engine (it reports no interface "
                              "version, this engine needs {}); rebuild the plugin and restart",
                              dllPath.string(), ECHELON_RENDERER_ABI_VERSION);
            PlatformFreeLibrary(library);
            return false;
        }

        if (const uint32_t version = versionFn(); version != ECHELON_RENDERER_ABI_VERSION) {
            ECHELON_LOG_ERROR("[RendererLoader] {} was built for renderer interface version {}, "
                              "this engine needs {}; rebuild the plugin and restart",
                              dllPath.string(), version, ECHELON_RENDERER_ABI_VERSION);
            PlatformFreeLibrary(library);
            return false;
        }

        // Create the renderer instance
        m_Renderer = createFn();
        if (!m_Renderer) {
            ECHELON_LOG_ERROR("[RendererLoader] CreateRenderer() returned null in {}", dllPath.string());
            PlatformFreeLibrary(library);
            return false;
        }

        m_DestroyFn = destroyFn;
        m_Path = dllPath;
        m_Info = m_Renderer->GetInfo();
        ECHELON_LOG_INFO("[RendererLoader] Loaded '{}' v{} by {}",
                         m_Info.Name, m_Info.Version, m_Info.Author);

        return true;
    }

    // ------------------------------------------------------------------
    // Unload
    // ------------------------------------------------------------------

    void RendererLoader::Unload() {
        if (!m_Renderer)
            return;

        // The library is left mapped on purpose (see the header).
        m_DestroyFn(m_Renderer);
        m_Renderer  = nullptr;
        m_DestroyFn = nullptr;

        ECHELON_LOG_INFO("[RendererLoader] Renderer unloaded.");
    }

} // namespace Echelon
