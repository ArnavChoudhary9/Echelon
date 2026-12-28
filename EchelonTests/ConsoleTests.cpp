#include <doctest.h>

#include "FakeWindow.hpp"

#include "Echelon/Console/Console.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Logger/Logger.hpp"
#include "Echelon/Renderer/RendererService.hpp"

#include <stdexcept>
#include <string>
#include <vector>

using namespace Echelon;
using Console::Args;
using Console::ExecResult;
using Names = std::vector<std::string>;

namespace {
    // The registry, the fallback and the log levels are process-wide: undo everything, even after a failed REQUIRE.
    struct ConsoleFixture {
        ~ConsoleFixture() {
            Console::SetFallback(nullptr);
            for (const auto& command : Console::List())
                Console::Unregister(command.Name);
            spdlog::set_level(spdlog::level::trace);   // what every engine logger starts at
        }

        uint64_t Start = LogBuffer::Get().LatestSeq();

        /** Entries with this source since the test started. */
        std::vector<LogEntry> Entries(const std::string& source = "Console") const {
            std::vector<LogEntry> entries;
            LogBuffer::Get().ReadSince(Start, entries);
            std::erase_if(entries, [&](const LogEntry& e) { return e.Source != source; });
            return entries;
        }
    };

    void Nothing(const Args&) {}
}

// ---- Registry ----------------------------------------------------------

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a registered command runs with its arguments") {
    Args got;
    Console::Register("test_cmd", "test_cmd <a>", "help", [&](const Args& args) { got = args; });
    CHECK(Console::Execute("  test_cmd a \"b c\" -x ") == ExecResult::Ok);
    CHECK(got == Args{ "a", "b c", "-x" });
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: registering a name again replaces the command and warns") {
    int calls = 0;
    Console::Register("test_cmd", "old", "old help", [](const Args&) { FAIL_CHECK("replaced command ran"); });
    Console::Register("test_cmd", "new", "new help", [&](const Args&) { ++calls; });
    CHECK(Console::Execute("test_cmd") == ExecResult::Ok);
    CHECK(calls == 1);

    const auto commands = Console::List();
    REQUIRE(commands.size() == 1);
    CHECK(commands[0].Usage == "new");
    CHECK(commands[0].Help == "new help");

#ifndef ECHELON_DIST   // the warning is a log macro
    const auto logs = Entries("ECHELON");
    REQUIRE(logs.size() == 1);
    CHECK(logs[0].Level == LogLevel::Warn);
    CHECK(logs[0].Message.find("'test_cmd' is already registered") != std::string::npos);
#endif
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: an unregistered command is unknown") {
    Console::Register("test_cmd", "", "", Nothing);
    Console::Unregister("test_cmd");
    Console::Unregister("test_never_registered");   // harmless
    CHECK(Console::Execute("test_cmd") == ExecResult::Unknown);
    CHECK(Console::List().empty());
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a command may unregister itself while it runs") {
    std::string got;
    Console::Register("test_cmd", "", "", [&got, text = std::string(200, 'x')](const Args&) {
        Console::Unregister("test_cmd");
        got = text;
    });
    CHECK(Console::Execute("test_cmd") == ExecResult::Ok);
    CHECK(got == std::string(200, 'x'));
    CHECK(Console::Execute("test_cmd") == ExecResult::Unknown);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: List is sorted by name") {
    for (const char* name : { "test_b", "test_c", "test_a" })
        Console::Register(name, "", "", Nothing);
    Names names;
    for (const auto& command : Console::List())
        names.push_back(command.Name);
    CHECK(names == Names{ "test_a", "test_b", "test_c" });
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: Complete returns the sorted names with that prefix") {
    for (const char* name : { "test_b", "other", "test_a" })
        Console::Register(name, "", "", Nothing);
    CHECK(Console::Complete("test_") == Names{ "test_a", "test_b" });
    CHECK(Console::Complete("test_a") == Names{ "test_a" });
    CHECK(Console::Complete("") == Names{ "other", "test_a", "test_b" });
    CHECK(Console::Complete("test_ab").empty());
    CHECK(Console::Complete("T").empty());   // case-sensitive
}

// ---- Execute -----------------------------------------------------------

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a blank line is Empty and never reaches the fallback") {
    Console::SetFallback([](const std::string&) { FAIL_CHECK("fallback ran"); return true; });
    CHECK(Console::Execute("") == ExecResult::Empty);
    CHECK(Console::Execute(" \t\n") == ExecResult::Empty);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a line nobody handles is Unknown") {
    CHECK(Console::Execute("test_nope {x}") == ExecResult::Unknown);
    CHECK(Console::Execute("\"\"") == ExecResult::Unknown);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a command that throws is Failed and prints the error") {
    Console::Register("test_throw", "", "", [](const Args&) { throw std::runtime_error("bad {} {0}"); });
    CHECK(Console::Execute("test_throw") == ExecResult::Failed);
    const auto entries = Entries();
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Level == LogLevel::Error);
    CHECK(entries[0].Message == "'test_throw' failed: bad {} {0}");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: throwing something other than std::exception is Failed too") {
    Console::Register("test_throw", "", "", [](const Args&) { throw 42; });
    CHECK(Console::Execute("test_throw") == ExecResult::Failed);
    const auto entries = Entries();
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Message == "'test_throw' failed: unknown exception");
}

// ---- Fallback ----------------------------------------------------------

TEST_CASE_FIXTURE(ConsoleFixture, "Console: the fallback gets the untouched line") {
    std::string got;
    Console::SetFallback([&](const std::string& line) { got = line; return true; });
    CHECK(Console::Execute("  print(\"a  b\") {0}") == ExecResult::Ok);
    CHECK(got == "  print(\"a  b\") {0}");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: commands win over the fallback") {
    Console::Register("test_cmd", "", "", Nothing);
    Console::SetFallback([](const std::string&) { FAIL_CHECK("fallback ran"); return true; });
    CHECK(Console::Execute("test_cmd") == ExecResult::Ok);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a line the fallback declines is Unknown") {
    Console::SetFallback([](const std::string&) { return false; });
    CHECK(Console::Execute("test_nope") == ExecResult::Unknown);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: a fallback that throws is Failed") {
    Console::SetFallback([](const std::string&) -> bool { throw std::runtime_error("boom"); });
    CHECK(Console::Execute("test_nope") == ExecResult::Failed);
    const auto entries = Entries();
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Message == "'test_nope' failed: boom");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: nullptr clears the fallback") {
    Console::SetFallback([](const std::string&) { return true; });
    Console::SetFallback(nullptr);
    CHECK(Console::Execute("test_nope") == ExecResult::Unknown);
}

// ---- Tokenize ----------------------------------------------------------

TEST_CASE("Console: Tokenize splits on any whitespace") {
    CHECK(Console::Tokenize("  a\tb \n c ") == Args{ "a", "b", "c" });
    CHECK(Console::Tokenize("").empty());
    CHECK(Console::Tokenize(" \t\r\n ").empty());
}

TEST_CASE("Console: Tokenize keeps quoted text together") {
    CHECK(Console::Tokenize(R"(open "My  Project" -x)") == Args{ "open", "My  Project", "-x" });
    CHECK(Console::Tokenize(R"(a"b c"d)") == Args{ "ab cd" });
}

TEST_CASE("Console: Tokenize keeps an empty quoted argument") {
    CHECK(Console::Tokenize(R"(a "" b)") == Args{ "a", "", "b" });
}

TEST_CASE("Console: Tokenize runs an unclosed quote to the end of the line") {
    CHECK(Console::Tokenize(R"(open "My  Proj x)") == Args{ "open", "My  Proj x" });
    CHECK(Console::Tokenize(R"(a")") == Args{ "a" });
}

TEST_CASE("Console: Tokenize treats a backslash as an escape only before a quote") {
    CHECK(Console::Tokenize(R"(say "a \"b\" c" \"z)") == Args{ "say", R"(a "b" c)", R"("z)" });
    CHECK(Console::Tokenize(R"(C:\x\y \n)") == Args{ R"(C:\x\y)", R"(\n)" });
    CHECK(Console::Tokenize("a\\") == Args{ "a\\" });
}

TEST_CASE("Console: Tokenize passes non-ASCII bytes through") {
    CHECK(Console::Tokenize("h\xc3\xa9llo \xff") == Args{ "h\xc3\xa9llo", "\xff" });
}

// ---- Print -------------------------------------------------------------

TEST_CASE_FIXTURE(ConsoleFixture, "Console: Print adds a LogBuffer entry with source Console") {
    Console::Print(LogLevel::Warn, "text {}");
    const auto entries = Entries();
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Level == LogLevel::Warn);
    CHECK(entries[0].Message == "text {}");
}

// ---- Built-ins (no application, no renderer) ---------------------------

TEST_CASE_FIXTURE(ConsoleFixture, "Console: RegisterBuiltins adds the documented commands") {
    Console::RegisterBuiltins();
    CHECK(Console::Complete("") == Names{ "help", "log_level", "renderer", "stats", "vsync" });
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: help lists every command") {
    Console::RegisterBuiltins();
    Console::Register("test_cmd", "test_cmd {0}", "Help with {}", Nothing);
    CHECK(Console::Execute("help") == ExecResult::Ok);
    const auto entries  = Entries();
    const auto commands = Console::List();
    REQUIRE(entries.size() == commands.size());
    for (size_t i = 0; i < commands.size(); ++i)
        CHECK(entries[i].Message == commands[i].Usage + " - " + commands[i].Help);
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: help <cmd> shows that command only") {
    Console::RegisterBuiltins();
    Console::Register("test_cmd", "test_cmd <a>", "Does it.", Nothing);
    Console::Execute("help test_cmd");
    const auto entries = Entries();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].Message == "Usage: test_cmd <a>");
    CHECK(entries[1].Message == "Does it.");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: help for an unknown command warns and shows the usage") {
    Console::RegisterBuiltins();
    CHECK(Console::Execute("help {x}") == ExecResult::Ok);
    const auto entries = Entries();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].Level == LogLevel::Warn);
    CHECK(entries[0].Message == "Unknown command '{x}'.");
    CHECK(entries[1].Message == "Usage: help [cmd]");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: log_level drops lines below the level") {
    Console::RegisterBuiltins();
    Logger logger("ConsoleTests");
    logger.AddSink(LogBuffer::Get().GetSink());
    CHECK(Console::Execute("log_level warn") == ExecResult::Ok);
    logger.Info("hidden");
    logger.Warn("shown");

    const auto logs = Entries("ConsoleTests");
    REQUIRE(logs.size() == 1);
    CHECK(logs[0].Message == "shown");
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: log_level reports the level, even when logging is off") {
    Console::RegisterBuiltins();
    Logger logger("ConsoleTests");   // Dist has no engine logger to read the level from
    for (const std::string level : { "trace", "debug", "info", "warn", "error", "off" }) {
        CAPTURE(level);
        Start = LogBuffer::Get().LatestSeq();
        Console::Execute("log_level " + level);
        Console::Execute("log_level");
        const auto entries = Entries();
        REQUIRE(entries.size() == 2);
        CHECK(entries[0].Message == "Log level: " + level);
        CHECK(entries[1].Message == "Log level: " + level);
    }
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: built-ins given bad arguments print their usage") {
    Console::RegisterBuiltins();
    for (const std::string line : { "help a b", "log_level loud", "log_level info warn", "vsync maybe",
                                    "vsync on off", "renderer x", "stats x" }) {
        CAPTURE(line);
        Start = LogBuffer::Get().LatestSeq();
        CHECK(Console::Execute(line) == ExecResult::Ok);
        const auto entries = Entries();
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].Level == LogLevel::Warn);
        CHECK(entries[0].Message.starts_with("Usage: " + line.substr(0, line.find(' '))));
    }
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: renderer commands say so when no renderer is active") {
    Console::RegisterBuiltins();
    for (const std::string line : { "vsync", "vsync off", "stats" }) {
        CAPTURE(line);
        Start = LogBuffer::Get().LatestSeq();
        CHECK(Console::Execute(line) == ExecResult::Ok);
        const auto entries = Entries();
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].Level == LogLevel::Warn);
        CHECK(entries[0].Message == "No active renderer.");
    }
}

TEST_CASE_FIXTURE(ConsoleFixture, "Console: renderer says that none is loaded, and why") {
    Console::RegisterBuiltins();
    FakeWindow window;
    Renderer::Get().Select("MissingTestRenderer");
    Renderer::Get().Init(window);
    const std::string problem = Renderer::Get().GetProblem();
    Start = LogBuffer::Get().LatestSeq();
    CHECK(Console::Execute("renderer") == ExecResult::Ok);
    Renderer::Get().Shutdown();

    const auto entries = Entries();
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].Level == LogLevel::Warn);
    CHECK(entries[0].Message == "No renderer loaded. " + problem);
    CHECK(entries[1].Message.starts_with("Installed renderers: "));
    CHECK(entries[1].Message.find("(active)") == std::string::npos);
}
