#include "Application.hpp"
#include "Core/Clock.hpp"
#include "Instrumentation/Instrumentation.hpp"
#include "Core/Base.hpp"
#include "Core/Version.hpp"
#include "Platform/Window.hpp"
#include "Platform/Input.hpp"
#include "Platform/OS.hpp"
#include "Project/Project.hpp"
#include "Renderer/RendererService.hpp"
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
        m_Logger.AddSink(FileSink(OS::GetUserStateDir() / (config.Name + ".log")));
        m_Logger.AddSink(LogBuffer::Get().GetSink());

        m_Logger.Info("Echelon {}", kVersion);
        m_Logger.Info(
            "Application '{}' initialized with size {}x{}",
            m_Config.Name,
            m_Config.WindowDimensions.Width,
            m_Config.WindowDimensions.Height
        );

        // ---- Initialize the asset system ----
        // Before the project so scene loading can route through the asset pipeline
        // (SceneImporter).
        AssetManager::Get().Init();

        // ---- Initialize Project ----
        InitializeProject();

        // ---- Create platform Window ----
        WindowDesc winDesc = config.WindowDescription;
        winDesc.Title  = config.WindowTitle.empty() ? config.Name : config.WindowTitle;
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

        // ---- Create the GPU device, then load + initialise the renderer ----
        // Done here (after the window exists) so both are ready before any layer's
        // OnAttach runs. The start scene's assets were loaded without a device, so upload
        // them first. The renderer was selected in InitializeProject.
        if (m_Window)
        {
            if (!GraphicsAPI::Init()) {
                const std::string error = "Failed to initialize the graphics device.";
                m_Logger.Error("{}", error);
                // Nothing above can run without a device. ~Application will not run, so
                // release what it would have, in its order.
                Project::SetActive(nullptr);
                m_Project = nullptr;
                AssetManager::Get().Shutdown();
                GraphicsAPI::Shutdown();
                s_Instance = nullptr;
                throw std::runtime_error(error);
            }

            AssetManager::Get().UploadLoaded(*GraphicsAPI::GetDevice());
            Renderer::Get().Init(*m_Window);
            // m_Logger, because the ECHELON_LOG macros are compiled out in Dist.
            if (const std::string& problem = Renderer::Get().GetProblem(); !problem.empty())
                m_Logger.Error("{}", problem);
            else
                m_Logger.Info("Renderer '{}' initialized.", Renderer::Get().GetName());
        }

        // ---- Register the built-in console commands ----
        Console::RegisterBuiltins();

        // ---- Initialise ImGui ----
        // After the GPU device so the GL context + glad loader exist. Overlays drive
        // their UI through OnImGUI* hooks each frame (see Run()).
        if (m_Window && config.UseImGui)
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

    void Application::NotifyCrash() {
        for (auto& layer : m_LayerStack) {
            try { layer->OnCrash(); }
            catch (const std::exception& e) { m_Logger.Error("Recovery failed: {}", e.what()); }
            catch (...) { m_Logger.Error("Recovery failed"); }
        }
    }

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
        const bool requested = m_Config.Args.GetArgCount() > 1 && m_Config.Args.GetArg(1);
        if (requested)
            projectPath = m_Config.Args.GetArg(1);

        // ~Application won't run after a throw from the constructor, so release what it would have.
        const auto fail = [this](const std::string& problem) {
            Project::SetActive(nullptr);
            m_Project = nullptr;
            AssetManager::Get().Shutdown();
            s_Instance = nullptr;
            throw std::runtime_error(problem + " Nothing was changed.");
        };
        if (m_Config.ReadOnlyProject) {
            // Held until exit: no asset gets a .meta written.
            m_NoMetaWrites = std::make_shared<AssetManager::LookOnly>();
            if (requested) m_Project = Project::Open(projectPath, true);
            if (!m_Project) fail("Could not open a project at '" + (requested ? projectPath.string() : "") + "'.");
        } else {
            m_Project = !requested && m_Config.OpenDefaultProject ? m_Config.OpenDefaultProject()
                                                                  : Project::LoadOrCreate(projectPath);
        }

        // The one place that picks this run's renderer: before the start scene, whose shaders
        // and templates are looked up in that renderer's folder.
        const std::string saved = m_Project ? m_Project->GetConfig().Renderer : std::string();
        Renderer::Get().Select(saved.empty() ? m_Config.DefaultRenderer : saved);

        if (!m_Project) {
            m_Logger.Error("Could not open or create a project{}; nothing can be saved.",
                           !requested && m_Config.OpenDefaultProject ? "" : " at " + projectPath.string());
            return;
        }
        m_Logger.Info("Project '{}' opened.", m_Project->GetConfig().Name);

        if (m_Config.ReadOnlyProject) {
            if (!m_Project->OpenExistingStartScene()) {
                const std::string start = m_Project->GetConfig().StartScene.string();
                fail("Could not open the start scene '" + (start.empty() ? "Default.ehscene" : start) + "' of " +
                     m_Project->GetRootDirectory().string() + ": it is missing, broken or outside the project.");
            }
        }
        // Create() already adopts a fresh scene.
        else if (!m_Project->GetCurrentScene())
            m_Project->OpenStartScene();
    }
}
