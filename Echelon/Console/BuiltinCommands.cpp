#include "Console.hpp"

#include "Echelon/Application/Application.hpp"
#include "Echelon/Core/Base.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Renderer/RendererAPI.hpp"
#include "Echelon/Renderer/RendererService.hpp"

#include "spdlog/spdlog.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace Echelon::Console {

    namespace {
        constexpr std::pair<const char*, spdlog::level::level_enum> k_LogLevels[] = {
            { "trace", spdlog::level::trace }, { "debug", spdlog::level::debug },
            { "info",  spdlog::level::info  }, { "warn",  spdlog::level::warn  },
            { "error", spdlog::level::err   }, { "off",   spdlog::level::off   },
        };

        void Info(const std::string& message) { Print(LogLevel::Info, message); }
        void Warn(const std::string& message) { Print(LogLevel::Warn, message); }

        RendererAPI* ActiveRenderer() {
            RendererAPI* renderer = Renderer::Get().GetActive();
            if (!renderer)
                Warn("No active renderer.");
            return renderer;
        }

        // `fn` returns false on invalid arguments, which prints the usage.
        void RegisterBuiltin(const std::string& usage, const std::string& help,
                             std::function<bool(const Args&)> fn) {
            Register(usage.substr(0, usage.find(' ')), usage, help,
                     [usage, fn = std::move(fn)](const Args& args) {
                         if (!fn(args))
                             Warn("Usage: " + usage);
                     });
        }

        bool Help(const Args& args) {
            if (args.size() > 1)
                return false;

            const auto commands = List();
            if (args.empty()) {
                for (const auto& command : commands)
                    Info(command.Usage + " - " + command.Help);
                return true;
            }

            const auto it = std::ranges::find(commands, args[0], &CommandInfo::Name);
            if (it == commands.end()) {
                Warn("Unknown command '" + args[0] + "'.");
                return false;
            }
            Info("Usage: " + it->Usage);
            Info(it->Help);
            return true;
        }

        bool SetLogLevel(const Args& args) {
            if (args.size() > 1)
                return false;

            if (!args.empty()) {
                const auto it = std::ranges::find(k_LogLevels, args[0],
                    [](const auto& entry) { return std::string_view(entry.first); });
                if (it == std::end(k_LogLevels))
                    return false;
                spdlog::set_level(it->second);
            }

            // Skip spdlog's unnamed default logger: the engine never uses it, and it starts at info.
            auto level = spdlog::level::trace;
            spdlog::apply_all([&](const Ref<spdlog::logger>& logger) {
                if (!logger->name().empty())
                    level = logger->level();
            });
            const auto it = std::ranges::find(k_LogLevels, level,
                                              [](const auto& entry) { return entry.second; });
            Info(std::string("Log level: ") + (it != std::end(k_LogLevels) ? it->first : "fatal"));
            return true;
        }

        bool VSync(const Args& args) {
            if (args.size() > 1 || (!args.empty() && args[0] != "on" && args[0] != "off"))
                return false;

            // An active renderer also means that there is an application with a window.
            if (ActiveRenderer()) {
                Window& window = Application::Get().GetWindow();
                if (!args.empty())
                    window.SetVSync(args[0] == "on");
                Info(window.IsVSync() ? "VSync: on" : "VSync: off");
            }
            return true;
        }

        bool ShowRenderer(const Args& args) {
            if (!args.empty())
                return false;

            if (const std::string& problem = Renderer::Get().GetProblem(); !problem.empty())
                Warn("No renderer loaded. " + problem);
            else if (const RendererAPI* renderer = ActiveRenderer()) {
                const RendererInfo info = renderer->GetInfo();
                Info(fmt::format("{} v{} by {}", info.Name, info.Version, info.Author));
            }

            // Folder names, which need not match what a plugin calls itself.
            const Renderer& service = Renderer::Get();
            const bool running = service.GetActive() && service.GetProblem().empty();
            std::string list;
            for (const std::string& name : RendererLoader::InstalledRenderers()) {
                list += (list.empty() ? "" : ", ") + name;
                if (running && name == service.GetName())
                    list += " (active)";
            }
            Info("Installed renderers: " + (list.empty() ? "none" : list));
            return true;
        }

        bool Stats(const Args& args) {
            if (!args.empty())
                return false;

            if (const RendererAPI* renderer = ActiveRenderer())
                Info(fmt::format("Draw calls: {}, last frame: {:.2f} ms",
                                 renderer->GetStats().DrawCalls,
                                 Application::Get().GetFrameDuration() * 1000.0f));
            return true;
        }
    }

    void RegisterBuiltins() {
        RegisterBuiltin("help [cmd]", "Lists all commands, or shows one command's usage and help.", Help);
        RegisterBuiltin("log_level [trace|debug|info|warn|error|off]",
                        "Shows or sets the lowest level that is recorded. Dropped lines are gone for good, "
                        "unlike the console panel's level filter, which only changes what is shown.",
                        SetLogLevel);
        RegisterBuiltin("vsync [on|off]", "Shows or sets VSync.", VSync);
        RegisterBuiltin("renderer", "Shows the active renderer (or why none is loaded) and lists the installed ones.", ShowRenderer);
        RegisterBuiltin("stats", "Shows the draw calls and duration of the last frame.", Stats);
    }

} // namespace Echelon::Console
