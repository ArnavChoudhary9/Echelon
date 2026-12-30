#include "OpenGLGraphicsAPI.hpp"
#include "OpenGLDevice.hpp"
#include "OpenGLTexture.hpp"
#include "Echelon/Core/Log.hpp"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <iostream>

namespace Echelon {

    // ---- GL debug callback (OpenGL 4.3+) ----
#ifdef ECHELON_DEBUG
    static void GLAPIENTRY GLDebugCallback(GLenum /*source*/, GLenum type,
                                           GLuint /*id*/, GLenum severity,
                                           GLsizei /*length*/, const GLchar* message,
                                           const void* /*userParam*/)
    {
        if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;

        switch (type) {
            case GL_DEBUG_TYPE_ERROR:
                ECHELON_LOG_ERROR("[OpenGL] {}", message);
                break;
            case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR:
            case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:
                ECHELON_LOG_WARN("[OpenGL] {}", message);
                break;
            default:
                ECHELON_LOG_INFO("[OpenGL] {}", message);
                break;
        }
    }
#endif

    OpenGLGraphicsAPI::OpenGLGraphicsAPI()
    {
    }

    OpenGLGraphicsAPI::~OpenGLGraphicsAPI()
    {
        if (m_BlitSource) glDeleteFramebuffers(1, &m_BlitSource);   // shut down before the window is
    }

    bool OpenGLGraphicsAPI::InitGlad()
    {
        if (m_GladInitialized) return true;

        int version = gladLoadGL((GLADloadfunc)glfwGetProcAddress);
        if (!version) {
            ECHELON_LOG_ERROR("Failed to initialise glad (OpenGL loader)");
            return false;
        }

        // Below 4.6 the functions the engine calls are null. No other GL call before this.
        if (version < GLAD_MAKE_VERSION(4, 6)) {
            const std::string message = "OpenGL 4.6 is needed, but this graphics driver offers only " +
                std::to_string(GLAD_VERSION_MAJOR(version)) + "." + std::to_string(GLAD_VERSION_MINOR(version)) +
                ". Update the driver, or use a GPU that supports OpenGL 4.6.";
            ECHELON_LOG_ERROR("{}", message);
#ifdef ECHELON_DIST
            std::cerr << message << '\n';   // the log macros are empty there
#endif
            return false;
        }

        ECHELON_LOG_INFO("OpenGL loaded: {}.{}", GLAD_VERSION_MAJOR(version), GLAD_VERSION_MINOR(version));
        ECHELON_LOG_INFO("  Vendor:   {}", reinterpret_cast<const char*>(glGetString(GL_VENDOR)));
        ECHELON_LOG_INFO("  Renderer: {}", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
        ECHELON_LOG_INFO("  Version:  {}", reinterpret_cast<const char*>(glGetString(GL_VERSION)));

#ifdef ECHELON_DEBUG
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(GLDebugCallback, nullptr);
        glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, nullptr, GL_FALSE);
#endif

        // Without it cube maps (reflections, ambient, point shadows) filter each face alone and show its edges.
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

        m_GladInitialized = true;
        return true;
    }

    bool OpenGLGraphicsAPI::InitLoader()
    {
        return InitGlad();
    }

    Ref<Device> OpenGLGraphicsAPI::CreateDevice()
    {
        if (!m_GladInitialized) {
            InitGlad();
        }
        return CreateRef<OpenGLDevice>();
    }

    void OpenGLGraphicsAPI::Submit(const Ref<CommandBuffer>& /*commandBuffer*/)
    {
        // OpenGL is immediate-mode.  Commands have already executed.
        // Nothing to do here.
    }

    void OpenGLGraphicsAPI::BeginFrame()
    {
        // No per-frame synchronisation needed in OpenGL
    }

    void OpenGLGraphicsAPI::EndFrame()
    {
        // Could insert a glFinish() for synchronisation if needed
    }

    void OpenGLGraphicsAPI::DrawToWindow(const Ref<Texture>& image)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_SCISSOR_TEST);   // it would clip both the clear and the blit
        const GLfloat background[4] = { 0.05f, 0.05f, 0.06f, 1.0f };
        glClearBufferfv(GL_COLOR, 0, background);
        if (!image) return;

        int width = 0, height = 0;
        glfwGetFramebufferSize(glfwGetCurrentContext(), &width, &height);

        if (!m_BlitSource) glGenFramebuffers(1, &m_BlitSource);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_BlitSource);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                               std::static_pointer_cast<OpenGLTexture>(image)->GetHandle(), 0);
        glBlitFramebuffer(0, 0, static_cast<GLint>(image->GetWidth()), static_cast<GLint>(image->GetHeight()),
                          0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    }

} // namespace Echelon
