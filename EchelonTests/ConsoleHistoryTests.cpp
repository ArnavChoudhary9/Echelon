#include <doctest.h>

// Only Linux lets a test move the user config folder (XDG_CONFIG_HOME).
#ifdef ECHELON_PLATFORM_LINUX

#include "Echelon/Platform/OS.hpp"
using namespace Echelon;   // ConsoleHistory.hpp expects its includer to do this
#include "ConsoleHistory.hpp"
#include "TempDir.hpp"

#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

using Lines = std::vector<std::string>;

namespace {
    // Points the user config folder at a TempDir, so the real history is never touched.
    struct ConfigFixture {
        ConfigFixture() {
            if (const char* old = std::getenv("XDG_CONFIG_HOME")) Previous = old;
            setenv("XDG_CONFIG_HOME", Dir.Path().c_str(), 1);
            REQUIRE(OS::GetUserConfigDir() == Dir.Path() / "Echelon");
        }
        ~ConfigFixture() {
            if (Previous) setenv("XDG_CONFIG_HOME", Previous->c_str(), 1);
            else unsetenv("XDG_CONFIG_HOME");
        }

        TempDir                    Dir;
        std::optional<std::string> Previous;
    };

    Lines Numbers(int first, int last) {
        Lines lines;
        for (int i = first; i <= last; ++i) lines.push_back(std::to_string(i));
        return lines;
    }
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: loading without a file gives no lines") {
    ConsoleHistory history;
    history.Load();
    CHECK(history.Get().empty());
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: Load reads oldest first and skips blank lines") {
    Dir.Write("Echelon/console_history", "help\n\nlog_level warn\n");
    ConsoleHistory history;
    history.Load();
    CHECK(history.Get() == Lines{ "help", "log_level warn" });
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: Load replaces the lines already in memory") {
    ConsoleHistory history;
    history.Add("old");
    Dir.Write("Echelon/console_history", "new\n");
    history.Load();
    CHECK(history.Get() == Lines{ "new" });
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: Add skips a repeat of the previous line only") {
    ConsoleHistory history;
    for (const char* line : { "a", "a", "b", "a" })
        history.Add(line);
    CHECK(history.Get() == Lines{ "a", "b", "a" });
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: Add keeps the newest 100 lines") {
    ConsoleHistory history;
    for (const auto& line : Numbers(1, 105))
        history.Add(line);
    CHECK(history.Get() == Numbers(6, 105));
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: Load keeps the newest 100 lines of a longer file") {
    std::string text;
    for (const auto& line : Numbers(1, 105))
        text += line + "\n";
    Dir.Write("Echelon/console_history", text);
    ConsoleHistory history;
    history.Load();
    CHECK(history.Get() == Numbers(6, 105));
}

TEST_CASE_FIXTURE(ConfigFixture, "ConsoleHistory: lines survive into the next session") {
    ConsoleHistory first;
    first.Add("say \"hi there\"");
    first.Add("  stats  ");

    ConsoleHistory second;
    second.Load();
    CHECK(second.Get() == Lines{ "say \"hi there\"", "  stats  " });
}

#endif // ECHELON_PLATFORM_LINUX
