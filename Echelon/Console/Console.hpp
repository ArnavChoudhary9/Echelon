#pragma once

/**
 * @file Console.hpp
 * @brief Process-wide console command registry.
 *
 * Engine, renderer, editor and (later) AngelScript register commands here; the
 * editor's Console panel calls Execute() with each typed line. A line whose first
 * word is not a registered command goes to the fallback (the script evaluator,
 * once one exists). Not compiled out in Dist, so shipped games can use it too.
 *
 * Main thread only. See docs/internal/src/plans/debug-console.md.
 */

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Echelon { enum class LogLevel : uint8_t; }   // Logger/LogBuffer.hpp

namespace Echelon::Console {

    using Args      = std::vector<std::string>;
    using CommandFn = std::function<void(const Args&)>;
    using Fallback  = std::function<bool(const std::string& line)>;  ///< true = handled

    struct CommandInfo { std::string Name, Usage, Help; };
    enum class ExecResult { Ok, Empty, Unknown, Failed };

    /**
     * @brief Register (or replace, with a warning) a command.
     *
     * A plugin must Unregister its commands, and clear its fallback, before it is
     * unloaded: the registry would otherwise hold code that no longer exists.
     */
    void Register(const std::string& name, const std::string& usage,
                  const std::string& help, CommandFn fn);
    void Unregister(const std::string& name);

    /** @brief Tokenize and run a line: command → fn, else fallback, else Unknown. */
    ExecResult Execute(const std::string& line);

    /** @brief Handler for lines that are not commands (nullptr clears). */
    void SetFallback(Fallback fn);

    /** @brief Reply to a typed line. Always reaches the console, even when log_level or Dist drops logs. */
    void Print(LogLevel level, const std::string& message);

    /** @brief All commands, sorted by name. */
    std::vector<CommandInfo> List();

    /** @brief Sorted command names starting with `prefix`. */
    std::vector<std::string> Complete(std::string_view prefix);

    /** @brief Whitespace split with "quoted args" and \" escapes. */
    Args Tokenize(std::string_view line);

    /** @brief help, log_level, vsync, renderer, stats. */
    void RegisterBuiltins();

} // namespace Echelon::Console
