#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Core/Base.hpp"
#include "Core/Log.hpp"

// Include compiled-in backend headers.
// Each include is guarded by its own ECHELON_GRAPHICS_BACKEND_* define so that
// multiple backends can be compiled into the same binary simultaneously.
#ifdef ECHELON_GRAPHICS_BACKEND_OPENGL
#include "Echelon/Platform/Backends/OpenGL/OpenGLGraphicsAPI.hpp"
#endif
// #ifdef ECHELON_GRAPHICS_BACKEND_VULKAN
// #include "Echelon/Platform/Backends/Vulkan/VulkanGraphicsAPI.hpp"
// #endif

namespace Echelon {

    static Scope<GraphicsAPI> s_Instance;
    static Ref<Device>        s_Device;

    bool GraphicsAPI::Init()
    {
        s_Instance = Create(GetDefaultBackend());
        if (s_Instance && s_Instance->InitLoader())
            s_Device = s_Instance->CreateDevice();
        if (s_Device)
            return true;

        ECHELON_LOG_ERROR("[GraphicsAPI] Failed to create the graphics device.");
        Shutdown();
        return false;
    }

    void GraphicsAPI::Shutdown()
    {
        s_Device   = nullptr;
        s_Instance = nullptr;
    }

    GraphicsAPI* GraphicsAPI::Get()       { return s_Instance.get(); }
    Ref<Device>  GraphicsAPI::GetDevice() { return s_Device; }

    Scope<GraphicsAPI> GraphicsAPI::Create(GraphicsBackend backend)
    {
        switch (backend)
        {
            case GraphicsBackend::OpenGL:
#ifdef ECHELON_GRAPHICS_BACKEND_OPENGL
                return CreateScope<OpenGLGraphicsAPI>();
#else
                ECHELON_LOG_ERROR("[GraphicsAPI] OpenGL backend was not compiled into this build.");
                break;
#endif

            case GraphicsBackend::Vulkan:
#ifdef ECHELON_GRAPHICS_BACKEND_VULKAN
                // return CreateScope<VulkanGraphicsAPI>();
                ECHELON_LOG_ERROR("[GraphicsAPI] Vulkan backend is not yet implemented.");
                break;
#else
                ECHELON_LOG_ERROR("[GraphicsAPI] Vulkan backend was not compiled into this build.");
                break;
#endif

            case GraphicsBackend::DirectX12:
#ifdef ECHELON_GRAPHICS_BACKEND_DIRECTX12
                // return CreateScope<DirectX12GraphicsAPI>();
                ECHELON_LOG_ERROR("[GraphicsAPI] DirectX12 backend is not yet implemented.");
                break;
#else
                ECHELON_LOG_ERROR("[GraphicsAPI] DirectX12 backend was not compiled into this build.");
                break;
#endif

            case GraphicsBackend::Metal:
#ifdef ECHELON_GRAPHICS_BACKEND_METAL
                // return CreateScope<MetalGraphicsAPI>();
                ECHELON_LOG_ERROR("[GraphicsAPI] Metal backend is not yet implemented.");
                break;
#else
                ECHELON_LOG_ERROR("[GraphicsAPI] Metal backend was not compiled into this build.");
                break;
#endif

            case GraphicsBackend::Headless:
            case GraphicsBackend::None:
            default:
                ECHELON_LOG_ERROR("[GraphicsAPI] No graphics backend selected (None/Headless/unknown).");
                break;
        }

        return nullptr;
    }

    GraphicsBackend GraphicsAPI::GetDefaultBackend()
    {
        // ECHELON_DEFAULT_GRAPHICS_BACKEND_* is set by premake to the first entry
        // of --graphics-backends.  It is independent of which backends are compiled,
        // so selecting OpenGL as default while also compiling Vulkan works correctly.
#if defined(ECHELON_DEFAULT_GRAPHICS_BACKEND_OPENGL)
        return GraphicsBackend::OpenGL;
#elif defined(ECHELON_DEFAULT_GRAPHICS_BACKEND_VULKAN)
        return GraphicsBackend::Vulkan;
#elif defined(ECHELON_DEFAULT_GRAPHICS_BACKEND_DIRECTX12)
        return GraphicsBackend::DirectX12;
#elif defined(ECHELON_DEFAULT_GRAPHICS_BACKEND_METAL)
        return GraphicsBackend::Metal;
#else
#   error "No default graphics backend set. Pass --graphics-backends=<name> to premake."
#endif
    }

} // namespace Echelon
