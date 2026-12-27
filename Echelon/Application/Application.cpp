#include "Application.hpp"
#include "Core/Clock.hpp"
#include "Instrumentation/Instrumentation.hpp"
#include "Core/Base.hpp"
#include "Platform/Window.hpp"
#include "Platform/Input.hpp"
#include "Project/Project.hpp"
#include "Renderer/RendererService.hpp"
#include "Renderer/RendererLoader.hpp"
#include "GraphicsAPI/GraphicsAPI.hpp"
#include "Asset/AssetManager.hpp"
#include "Console/Console.hpp"
#include "ImGui/ImGuiManager.hpp"
#include "Layer/Overlay.hpp"

#include <stdexcept>

namespace Echelon {
    Application* Application::s_Instance = nullptr;

    Application::Application(ApplicationConfig& config) 
        : m_Config(config), m_LayerStack(), m_Logger(config.Name)
    {
        s_Instance = this;
        m_Logger.AddSink(ConsoleSink);
        m_Logger.AddSink(FileSink(config.Name + ".log"));
        m_Logger.AddSink(LogBuffer::Get().GetSink());

        m_Logger.Info(
            "Application '{}' initialized with size {}x{}",
            m_Config.Name,
            m_Config.WindowDimensions.Width,
            m_Config.WindowDimensions.Height
        );

        // ---- Initialize the asset system ----
        // Before the project so scene loading can route through the asset pipeline
        // (SceneImporter), and before the renderer so the asset manager's
        // renderer-change listener is registered ahead of the first fire.
        AssetManager::Get().Init();

        // ---- Initialize Project ----
        InitializeProject();

        // ---- Create platform Window ----
        WindowDesc winDesc = config.WindowDescription;
        winDesc.Title  = config.Name;
        winDesc.Width  = config.WindowDimensions.Width;
        winDesc.Height = config.WindowDimensions.Height;
        m_Window = Window::Create(winDesc);

        if (m_Window)
        {
            m_Window->SetEventCallback(EH_BIND_EVENT_FN(OnEvent));
            m_Logger.Info("Platform window created ({}x{})", winDesc.Width, winDesc.Height);
        }

        // ---- Create platform Input ----
        m_Input = Input::Create(winDesc.Backend);

        // ---- Create the GPU device, then load + initialise the default renderer ----
        // Done here (after the window exists) so both are ready before any layer's
        // OnAttach runs. The start scene's assets were loaded without a device, so upload
        // them first. The default plugin name is renderer-agnostic and comes from the
        // application config (build-time ECHELON_DEFAULT_RENDERER).
        if (m_Window)
        {
            std::string error;
            if (!GraphicsAPI::Init())
                error = "Failed to initialize the graphics device.";
            else {
                AssetManager::Get().UploadLoaded(*GraphicsAPI::GetDevice());
                if (!Renderer::Get().Init(*m_Window, m_Config.DefaultRenderer))
                    error = "Failed to initialize renderer '" + m_Config.DefaultRenderer +
                        "' (library: " + RendererLoader::ResolveLibraryPath(m_Config.DefaultRenderer).string() + ").";
            }

            if (error.empty())
                m_Logger.Info("Renderer '{}' initialized.", Renderer::Get().GetActiveName());
            else {
                m_Logger.Error("{}", error);
                // Nothing above can run without a device and a renderer. ~Application will not
                // run, so release what it would have, in its order.
                Project::SetActive(nullptr);
                m_Project = nullptr;
                AssetManager::Get().Shutdown();
                Renderer::Get().Shutdown();
                GraphicsAPI::Shutdown();
                s_Instance = nullptr;
                throw std::runtime_error(error);
            }
        }

        // ---- Register the built-in console commands ----
        Console::RegisterBuiltins();

        // ---- Initialise ImGui ----
        // After the renderer so the GL context + glad loader exist. Overlays drive
        // their UI through OnImGUI* hooks each frame (see Run()).
        if (m_Window && Renderer::Get().HasActive())
        {
            m_ImGui = CreateScope<ImGuiManager>();
            m_ImGui->Init(*m_Window);
        }
    };

    Application::~Application() {
        m_Running = false;

        // Shut ImGui down first, while the window / GL context is still current
        // (its backends delete GL objects like the font texture).
        if (m_ImGui) {
            m_ImGui->Shutdown();
            m_ImGui = nullptr;
        }

        // Tear down while the window / GL context is still alive. Order mirrors
        // setup in reverse:
        //   1. Detach layers — they release the GPU resources created in OnAttach.
        //   2. Release the active project and its scene. Scene mesh/material
        //      components own GPU handles (vertex buffers, pipelines), and the
        //      scene is co-owned by the static Project::s_ActiveProject. Without
        //      an explicit release here the scene would be destroyed at program
        //      exit — after the window (and its GL context) is gone — calling
        //      glDelete* on a dead context and crashing. Dropping both owning refs
        //      now frees those handles while the context is still current.
        //   3. Shut the renderer down (releases its own GPU resources).
        //   4. Release the GPU device, which all of the above used.
        //
        // m_Window is declared after m_LayerStack, so relying on member destruction
        // order alone would run all of this on a dead GL context.
        m_LayerStack.Clear();

        Project::SetActive(nullptr);
        m_Project = nullptr;

        // Release cached assets (and their GPU handles) while the GL context is
        // still alive — mirrors the scene/renderer teardown ordering above.
        AssetManager::Get().Shutdown();

        Renderer::Get().Shutdown();
        GraphicsAPI::Shutdown();
    };

    void Application::Run() {
        ECHELON_PROFILE_FUNCTION();
        m_Logger.Trace("Application is running...");

        while (m_Running) {
            ECHELON_PROFILE_SCOPE("Update Loop");
            double frameStart = m_Window ? m_Window->GetTime() : 0.0;
            
            // --- Poll platform events ---
            if (m_Window)
                m_Window->PollEvents();

            if (auto* graphics = GraphicsAPI::Get())
                graphics->BeginFrame();

            // --- Hot-reload changed assets ---
            AssetManager::Get().Update();

            // --- Update layers ---
            for (auto& layer : m_LayerStack) {
                layer->OnUpdate(m_FrameDuration);
            }

            // --- Window picture: what the layers rendered above, unless the app shows it itself ---
            if (auto* graphics = GraphicsAPI::Get()) {
                const Renderer& renderer = Renderer::Get();
                graphics->DrawToWindow(renderer.IsWindowOutput() ? renderer.GetOutput() : nullptr);
            }

            // --- ImGui frame: dockspace + overlay panels, drawn on top ---
            // The three OnImGUI* hooks are dispatched in phase order so one overlay's dockspace
            // (OnImGUIBegin) can host every overlay's panels (OnImGUIRender) before it is
            // closed (OnImGUIEnd).
            if (m_ImGui && m_ImGui->IsInitialized()) {
                m_ImGui->BeginFrame();
                for (auto& layer : m_LayerStack)
                    if (auto* overlay = dynamic_cast<Overlay*>(layer.get())) overlay->OnImGUIBegin();
                for (auto& layer : m_LayerStack)
                    if (auto* overlay = dynamic_cast<Overlay*>(layer.get())) overlay->OnImGUIRender();
                for (auto& layer : m_LayerStack)
                    if (auto* overlay = dynamic_cast<Overlay*>(layer.get())) overlay->OnImGUIEnd();
                m_ImGui->EndFrame();
            }

            // --- Present ---
            if (auto* graphics = GraphicsAPI::Get())
                graphics->EndFrame();
            if (m_Window)
                m_Window->SwapBuffers();

            // --- Check for close request ---
            if (m_Window && m_Window->ShouldClose())
                m_Running = false;

            double frameEnd = m_Window ? m_Window->GetTime() : 0.0;
            m_FrameDuration = static_cast<float>(frameEnd - frameStart);
        }
    };

    void Application::OnEvent(Event& event) {

        // Layers/overlays get first crack so they can VETO a window close (e.g. the
        // editor showing an unsaved-changes prompt). A layer marks the event Handled
        // to cancel the shutdown; OnWindowClose below then leaves m_Running untouched.
        m_LayerStack.OnEvent(event);

        EventDispatcher dispatcher(event);
        dispatcher.Dispatch<WindowCloseEvent>(EH_BIND_EVENT_FN(OnWindowClose));
    };
    
    void Application::OnEvent(Event&& event) {
        OnEvent(event);
    }

    void Application::PushLayer(Ref<Layer> layer) {
        m_LayerStack.PushLayer(layer);
    }

    void Application::PushOverlay(Ref<Overlay> overlay) {
        m_LayerStack.PushOverlay(overlay);
    }

    void Application::PopLayer(Ref<Layer> layer) {
        m_LayerStack.PopLayer(layer);
    }

    void Application::PopOverlay(Ref<Overlay> overlay) {
        m_LayerStack.PopOverlay(overlay);
    }

    void Application::InitializeProject() {
        // argv[0] = executable, argv[1] = project path (if present)
        fs::path projectPath = "./DefaultProject";
        if (m_Config.Args.GetArgCount() > 1 && m_Config.Args.GetArg(1))
            projectPath = m_Config.Args.GetArg(1);

        m_Project = Project::LoadOrCreate(projectPath);
        if (!m_Project) {
            m_Logger.Error("Could not open or create a project at {}; nothing can be saved.", projectPath.string());
            return;
        }
        m_Logger.Info("Project '{}' opened.", m_Project->GetConfig().Name);

        // Create() already adopts a fresh scene.
        if (!m_Project->GetCurrentScene())
            m_Project->OpenStartScene();
    }
}
