#include "RendererService.hpp"

#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/GraphicsAPI/Texture.hpp"
#include "Echelon/Platform/Window.hpp"
#include "Echelon/Renderer/VirtualRenderer.hpp"
#include "Echelon/Scene/SceneAssets.hpp"

#include <exception>
#include <vector>

namespace Echelon {

    // ------------------------------------------------------------------
    // Singleton
    // ------------------------------------------------------------------

    Renderer& Renderer::Get() {
        static Renderer s_Instance;
        return s_Instance;
    }

    // ------------------------------------------------------------------
    // Engine lifecycle
    // ------------------------------------------------------------------

    void Renderer::Select(const std::string& name) {
        m_Name = name;
        m_Folder.clear();
        for (const std::string& installed : RendererLoader::InstalledRenderers())
            if (installed == name)
                m_Folder = RendererLoader::RenderersDir() / installed;
    }

    void Renderer::Init(Window& window) {
        OnResize(window.GetWidth(), window.GetHeight());

        fs::path    where = RendererLoader::RenderersDir();   // the library, once there is one
        std::string reason;
        try {
            if (m_Folder.empty())
                reason = "it is not installed";
            else if (where = RendererLoader::ResolveLibraryPath(m_Name); !m_Loader.Load(where))
                reason = m_Loader.GetError();
            else if (m_Loader->Init(GraphicsAPI::GetDevice())) {
                m_Active = m_Loader.Get();
                return;
            } else
                reason = "its initialization failed; the log may say more";
        } catch (const std::exception& e) {
            reason = std::string("it failed with an exception: ") + e.what();
        } catch (...) {
            reason = "it failed with an unknown exception";
        }

        m_Loader.Unload();   // no Shutdown(): its Init() did not succeed
        m_Problem = "Could not use renderer '" + m_Name + "': " + reason + " (" + where.string() + ")";
        m_Virtual = CreateScope<VirtualRenderer>();
        m_Virtual->Init(GraphicsAPI::GetDevice());
        m_Active  = m_Virtual.get();
    }

    void Renderer::Shutdown() {
        if (m_Active)
            m_Active->Shutdown();
        m_Active  = nullptr;
        m_Virtual = nullptr;
        m_Loader.Unload();
        m_Problem.clear();
        m_Output  = nullptr;
        m_Name.clear();
        m_Folder.clear();
    }

    // ------------------------------------------------------------------
    // Rendering
    // ------------------------------------------------------------------

    void Renderer::Render(const Ref<Scene>& scene, const RenderView& view) {
        if (!scene)
            return;

        ResolveSceneAssets(*scene);
        if (m_Active && m_Output)
            m_Active->Render(scene, view, m_Output);
    }

    void Renderer::OnResize(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0)
            return;
        if (m_Output && m_Output->GetWidth() == width && m_Output->GetHeight() == height)
            return;

        const Ref<Device> device = GraphicsAPI::GetDevice();
        if (!device)
            return;

        TextureDesc desc;
        desc.Type      = TextureType::RenderTarget;
        desc.Format    = TextureFormat::RGBA8_UNORM;
        desc.Usage     = TextureUsage::RenderTarget | TextureUsage::Storage | TextureUsage::Sampled;
        desc.Width     = width;
        desc.Height    = height;
        desc.DebugName = "RendererOutput";
        m_Output = device->CreateTexture(desc);

        // New GPU memory holds garbage, which an app that does not render every frame would show.
        const std::vector<uint32_t> black(static_cast<size_t>(width) * height, 0xFF000000u);
        if (m_Output)
            m_Output->SetData(black.data(), black.size() * sizeof(uint32_t));
    }

} // namespace Echelon
