#include "Echelon/Echelon.hpp"
#include "CommandLine.hpp"
#include "EditorLayer.hpp"
#include "StartupProject.hpp"

#include <iostream>

using namespace Echelon;

class EchelonEditor : public Application {
public:
    EchelonEditor(ApplicationConfig& config) : Application(config) {
        // EditorLayer is the coordinator overlay; it spawns the panel overlays
        // (Toolbar/Viewport/Hierarchy/Inspector/Stats) in its OnAttach.
        PushOverlay(CreateRef<EditorLayer>());
    }
};

[[maybe_unused]] static const bool s_ArgsChecked = [] {
    CheckCommandLine = [](const ApplicationCommandLineArgs& args) { return CheckEditorArgs(args, std::cout, std::cerr); };
    return true;
}();

Scope<Application> CreateApplication(ApplicationCommandLineArgs& args) {
    ApplicationConfig config;
    config.Name = "Echelon Editor";
    config.WindowTitle = config.Name + " " + kVersion;
    config.OpenDefaultProject = [] { return OpenStartupProject(RendererLoader::ExecutableDir() / "DefaultProject"); };
    config.Args = args;
    config.WindowDimensions = { 1920, 1080 };

    return CreateScope<EchelonEditor>(config);
}
