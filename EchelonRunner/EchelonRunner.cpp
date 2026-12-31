#include "Echelon/Core/Version.hpp"
#include "RunnerLayer.hpp"

#include <iostream>
#include <string_view>

using namespace Echelon;

class EchelonRunner : public Application {
public:
    EchelonRunner(ApplicationConfig& config) : Application(config) {
        PushLayer(CreateRef<RunnerLayer>(m_Logger));
    }
};

[[maybe_unused]] static const bool s_ArgsChecked = [] {
    CheckCommandLine = [](const ApplicationCommandLineArgs& args) -> std::optional<int> {
        const std::string_view arg = args.GetArgCount() == 2 ? args.GetArg(1) : "";
        if (arg == "--version") {
            std::cout << "Echelon Runner " << kVersion << '\n';
            return 0;
        }
        const bool help = arg == "--help";
        if (help || arg.empty() || arg.starts_with('-')) {
            (help ? std::cout : std::cerr) <<
                "Usage: EchelonRunner <project>\n\n"
                "  project      a project folder or .ehproj file; its start scene is played.\n"
                "               Nothing in it is created or changed.\n";
            return help ? 0 : 2;
        }
        return std::nullopt;
    };
    return true;
}();

Scope<Application> CreateApplication(ApplicationCommandLineArgs& args) {
    ApplicationConfig config;
    config.Name = "Echelon Runner";   // names the log file
    config.Args = args;
    config.ReadOnlyProject = true;
    config.UseImGui = false;
    return CreateScope<EchelonRunner>(config);
}
