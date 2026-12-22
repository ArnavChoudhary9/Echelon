#include "Console.hpp"

// CONTRACT STUB (work package 0): compiles and links, does nothing.
// Replaced by feat/console-commands.

namespace Echelon::Console {

    void Register(const std::string&, const std::string&, const std::string&, CommandFn) {}
    void Unregister(const std::string&) {}
    ExecResult Execute(const std::string&) { return ExecResult::Unknown; }
    void SetFallback(Fallback) {}
    std::vector<CommandInfo> List() { return {}; }
    std::vector<std::string> Complete(std::string_view) { return {}; }
    Args Tokenize(std::string_view) { return {}; }
    void RegisterBuiltins() {}

} // namespace Echelon::Console
