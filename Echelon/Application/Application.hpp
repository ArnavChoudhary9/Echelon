#pragma once

#include "Echelon/Core/Base.hpp"
#include "Echelon/Layer/LayerStack.hpp"
#include "Echelon/Logger/Logger.hpp"
#include "Echelon/Events/Event.hpp"
#include "Echelon/Events/ApplicationEvent.hpp"
#include "Echelon/Platform/Window.hpp"
#include "Echelon/Platform/Input.hpp"
#include "Echelon/Project/Project.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Build-time default renderer plugin. The premake `--renderers=LIST` option
// bakes this define into the application; the fallback keeps the header
// self-contained if it is unset.
#ifndef ECHELON_DEFAULT_RENDERER
    #define ECHELON_DEFAULT_RENDERER "Ray"
#endif

namespace Echelon {
    class ImGuiManager;   // engine-owned ImGui context + backends (Echelon/ImGui/ImGuiManager.hpp)

    class ApplicationCommandLineArgs {
    public:
        ApplicationCommandLineArgs(int argc, char** argv) : m_Argc(argc), m_Argv(argv) {}

        /**
         * @brief Get the argument count.
         * 
         * @return int 
         */
        int GetArgCount() const { return m_Argc; }

        /**
         * @brief Get the argument at the specified index.
         * 
         * @param index The index of the argument to retrieve.
         * @return const char* The argument at the specified index, or nullptr if the index is out of bounds.
         */
        const char* GetArg(int index) const {
            if (index < m_Argc) {
                return m_Argv[index];
            }
            return nullptr;
        }
    
    private:
        int m_Argc;
        char** m_Argv;
    };

    class ApplicationConfig {
    public:
        ApplicationConfig() = default;
        ~ApplicationConfig() = default;

        std::string Name = "Echelon Application";   ///< Also names the log file.
        std::string WindowTitle;                     ///< Empty = Name.
        ApplicationCommandLineArgs Args = ApplicationCommandLineArgs(0, nullptr);
        Dimension WindowDimensions = { 1280, 720 };

        /** Platform window creation parameters. */
        WindowDesc WindowDescription;

        /**
         * Logical name / library base name of the renderer plugin the engine
         * loads at startup when the project names none. Defaults to the build-time
         * ECHELON_DEFAULT_RENDERER; user code may override before construction.
         */
        std::string DefaultRenderer = ECHELON_DEFAULT_RENDERER;

        /** Opens the project when the command line names none; unset = ./DefaultProject, created if missing. */
        std::function<Ref<Project>()> OpenDefaultProject;

        /**
         * @brief For a host that only runs a project: argv[1] and its start scene are opened without
         *        creating, repairing or writing anything, and the constructor throws if either can't be.
         */
        bool ReadOnlyProject = false;
        bool UseImGui = true;   ///< false: no ImGui context, so no OnImGUI* calls and no imgui.ini
    };

    /**
     * @brief Represents the core application class. Extend this class to create a custom application.
     * 
     */
    class Application {
    public:
        Application() = delete;
        /**
         * @brief Construct a new Application object
         * 
         * @param int argc Argument count from the command line.
         * @param char** argv Argument vector from the command line.
         */
        Application(ApplicationConfig&);
        ~Application();

        /**
         * @brief Get the singleton Application instance.
         * @return Application& Reference to the running application.
         */
        static Application& Get() { return *s_Instance; }

        /** @brief After Run() threw: let every layer rescue its unsaved work. Never throws. */
        void NotifyCrash();

        void Run();

        /**
         * @brief Handles events dispatched to the application.
         * 
         * @param Event& event The event to handle.
         */
        void OnEvent(Event&);
        void OnEvent(Event&&);

        // Layer management; Forwarded to LayerStack
        void PushLayer(Ref<Layer> layer);
        void PushOverlay(Ref<Overlay> overlay);
        void PopLayer(Ref<Layer> layer);
        void PopOverlay(Ref<Overlay> overlay);

        /**
         * @brief Get the application's Window.
         * @return Window& Reference to the platform window.
         */
        Window& GetWindow() { return *m_Window; }
        const Window& GetWindow() const { return *m_Window; }

        /**
         * @brief Get the current project.
         * 
         * @return Ref<Project> Shared pointer to the current project (may be null if loading/creation failed).
         */
        Ref<Project> GetProject() const { return m_Project; }

        /** @brief Duration of the last frame, in seconds. */
        float GetFrameDuration() const { return m_FrameDuration; }

        /** @brief Request a graceful shutdown; the run loop exits and layers detach cleanly. */
        void Close() { m_Running = false; }

        /**
         * @brief Close the app, then start the executable again with @p args (after
         *        argv[0]) once the Application has been fully destroyed. Used to switch
         *        projects: a fresh process means no leftover assets / GPU state.
         */
        void RequestRelaunch(std::vector<std::string> args) {
            m_RelaunchArgs = std::move(args);
            m_RelaunchRequested = true;
            Close();
        }
        bool IsRelaunchRequested() const { return m_RelaunchRequested; }
        const std::vector<std::string>& GetRelaunchArgs() const { return m_RelaunchArgs; }

        // Event Handlers
        bool OnWindowClose(WindowCloseEvent& e) {
            // If a layer already handled (vetoed) the close, cancel the OS close
            // request and keep the run loop alive. Otherwise, shut down gracefully.
            if (e.Handled) {
                if (m_Window) m_Window->SetShouldClose(false);
                return true;
            }
            m_Running = false;
            return true;
        };

    protected:
        bool m_Running = true;
        bool m_RelaunchRequested = false;
        std::vector<std::string> m_RelaunchArgs;

        ApplicationConfig m_Config;
        LayerStack m_LayerStack;
        Logger m_Logger;

        Scope<Window> m_Window;
        Scope<Input>  m_Input;
        Scope<ImGuiManager> m_ImGui;   // ImGui context + backends; drives OnImGUI* each frame
        float m_FrameDuration = 1/60.0f; // Default to 60 FPS frame time, to avoid division by zero on the first frame.

        Ref<Project> m_Project;

    private:
        std::shared_ptr<void> m_NoMetaWrites;   ///< ReadOnlyProject: an AssetManager::LookOnly

        /**
         * @brief Open the project given as argv[1] (else ApplicationConfig::OpenDefaultProject) and its start
         *        scene, creating or recovering them if needed. This is engine-level so every
         *        Echelon application benefits, not just the editor.
         */
        void InitializeProject();

        static Application* s_Instance;
    };
}

/**
 * @brief Create a Application object
 * 
 * @param int argc
 * @param char** argv
 * @return Echelon::Scope<Application>
 */
extern Echelon::Scope<Echelon::Application> CreateApplication(Echelon::ApplicationCommandLineArgs&);

namespace Echelon {
    /**
     * @brief Optional: called by main() before it opens a log or a window; a returned exit code ends the
     *        program there. Set it from a static initializer in the file that defines CreateApplication.
     */
    inline std::optional<int> (*CheckCommandLine)(const ApplicationCommandLineArgs&) = nullptr;
}
