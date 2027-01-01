#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include "Echelon/Application/Application.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/Logger/LogBuffer.hpp"

// libEchelon expects the executable to define this; the tests never start an application.
Echelon::Scope<Echelon::Application> CreateApplication(Echelon::ApplicationCommandLineArgs&) { return nullptr; }

int main(int argc, char** argv) {
#ifndef ECHELON_DIST
    // Engine logs go to the LogBuffer only: no terminal noise and no log file.
    Echelon::s_CoreLogger = Echelon::CreateRef<Echelon::Logger>("ECHELON");
    Echelon::s_CoreLogger->AddSink(Echelon::LogBuffer::Get().GetSink());
#endif
    const int result = doctest::Context(argc, argv).run();
    SHUTDOWN_ECHELON_LOGGER();
    return result;
}

#ifndef ECHELON_DIST
TEST_CASE("Test runner: the engine log is named after the executable") {
    CHECK(Echelon::EngineLogFile().filename() == "ECHELON-EchelonTests.log");
}
#endif

TEST_CASE("Test runner: engine logs reach the LogBuffer") {
    auto& buffer = Echelon::LogBuffer::Get();
    const uint64_t before = buffer.LatestSeq();
    ECHELON_LOG_INFO("hello {}", 42);
#ifndef ECHELON_DIST
    std::vector<Echelon::LogEntry> entries;
    buffer.ReadSince(before, entries);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Message == "hello 42");
    CHECK(entries[0].File == "EchelonTests/main.cpp");
#else
    CHECK(buffer.LatestSeq() == before);   // log macros compile to nothing in Dist
#endif
}
