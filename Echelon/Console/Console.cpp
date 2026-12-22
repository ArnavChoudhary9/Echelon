#include "Console.hpp"

#include "Echelon/Core/Log.hpp"
#include "Echelon/Logger/LogBuffer.hpp"

#include "spdlog/spdlog.h"

#include <cctype>
#include <exception>
#include <map>
#include <memory>
#include <utility>

namespace Echelon::Console {

    namespace {
        struct Command {
            CommandInfo                Info;
            std::shared_ptr<CommandFn> Fn;   // shared: a running command may replace or remove itself
        };

        // Storage stays in this TU so every .so/.dll shares one registry.
        std::map<std::string, Command, std::less<>>& Registry() {
            static std::map<std::string, Command, std::less<>> s_Commands;
            return s_Commands;
        }

        Fallback& FallbackHandler() {
            static Fallback s_Fallback;
            return s_Fallback;
        }
    }

    void Register(const std::string& name, const std::string& usage,
                  const std::string& help, CommandFn fn) {
        if (Registry().contains(name))
            ECHELON_LOG_WARN("[Console] Command '{}' is already registered; replacing it.", name);
        Registry().insert_or_assign(name, Command{ { name, usage, help }, std::make_shared<CommandFn>(std::move(fn)) });
    }

    void Unregister(const std::string& name) {
        Registry().erase(name);
    }

    ExecResult Execute(const std::string& line) {
        Args args = Tokenize(line);
        if (args.empty())
            return ExecResult::Empty;

        const std::string name = std::move(args.front());
        args.erase(args.begin());

        try {
            if (auto it = Registry().find(name); it != Registry().end()) {
                const auto fn = it->second.Fn;
                (*fn)(args);
                return ExecResult::Ok;
            }
            if (const Fallback fallback = FallbackHandler(); fallback && fallback(line))
                return ExecResult::Ok;
            return ExecResult::Unknown;
        } catch (const std::exception& e) {
            Print(LogLevel::Error, "'" + name + "' failed: " + e.what());
        } catch (...) {
            Print(LogLevel::Error, "'" + name + "' failed: unknown exception");
        }
        return ExecResult::Failed;
    }

    void SetFallback(Fallback fn) {
        FallbackHandler() = std::move(fn);
    }

    void Print(LogLevel level, const std::string& message) {
        const auto spdLevel = static_cast<spdlog::level::level_enum>(level);   // same order
        // The core logger is null in Dist, where logging is compiled out.
        if (const auto core = spdlog::get("ECHELON"); core && core->should_log(spdLevel))
            core->log(spdLevel, spdlog::string_view_t(message));
        else
            LogBuffer::Get().Push(level, "Console", message);
    }

    std::vector<CommandInfo> List() {
        std::vector<CommandInfo> commands;
        for (const auto& [name, command] : Registry())
            commands.push_back(command.Info);
        return commands;
    }

    std::vector<std::string> Complete(std::string_view prefix) {
        std::vector<std::string> names;
        for (auto it = Registry().lower_bound(prefix);
             it != Registry().end() && it->first.starts_with(prefix); ++it)
            names.push_back(it->first);
        return names;
    }

    Args Tokenize(std::string_view line) {
        Args        tokens;
        std::string token;
        bool        inToken = false;   // distinguishes "" (an empty argument) from no argument
        bool        quoted  = false;

        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (c == '\\' && i + 1 < line.size() && line[i + 1] == '"') {
                token += '"';
                inToken = true;
                ++i;
            } else if (c == '"') {
                quoted  = !quoted;
                inToken = true;
            } else if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
                if (inToken)
                    tokens.push_back(std::exchange(token, {}));
                inToken = false;
            } else {
                token += c;
                inToken = true;
            }
        }
        if (inToken)
            tokens.push_back(std::move(token));
        return tokens;
    }

} // namespace Echelon::Console
