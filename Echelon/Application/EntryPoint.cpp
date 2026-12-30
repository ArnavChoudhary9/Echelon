#include "Echelon/Core/Base.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/Instrumentation/Instrumentation.hpp"
#include "Application.hpp"
#include "Echelon/Platform/OS.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string_view>

// The trace grows with every frame, so a Release build records only on request (compiled out in Dist).
static void BeginProfile([[maybe_unused]] const char* name, [[maybe_unused]] const char* file) {
#ifndef ECHELON_DEBUG
    const char* wanted = std::getenv("ECHELON_PROFILE");
    if (!wanted || *wanted == '\0' || std::string_view(wanted) == "0") return;
#endif
    ECHELON_PROFILE_BEGIN_SESSION(name, Echelon::OS::GetUserStateDir() / file);
}

int main(int argc, char** argv) {
    Echelon::ApplicationCommandLineArgs args(argc, argv);
    if (Echelon::CheckCommandLine)
        if (const auto exitCode = Echelon::CheckCommandLine(args)) return *exitCode;

    // ------ Startup ------ //
    BeginProfile("Startup", "profile_startup.json");
    INIT_ECHELON_LOGGER()

    ECHELON_LOG_TRACE("Creating Application . . .");
    Echelon::Scope<Echelon::Application> app;
    try {
        ECHELON_PROFILE_SCOPE("CreateApplication");
        app = CreateApplication(args);
    } catch (const std::exception& e) {
        std::cerr << "Startup failed: " << e.what() << '\n';   // log macros are empty in Dist
        SHUTDOWN_ECHELON_LOGGER()
        return 1;
    }
    ECHELON_PROFILE_END_SESSION(); // End startup profiling session

    // ------ Runtime ------ //
    BeginProfile("Runtime", "profile_runtime.json");
    ECHELON_LOG_TRACE("Running Application . . .");
    try {
        app->Run();
    } catch (...) {
        try { throw; }
        catch (const std::exception& e) { std::cerr << "Fatal error: " << e.what() << '\n'; ECHELON_LOG_ERROR("Fatal error: {}", e.what()); }
        catch (...) { std::cerr << "Fatal error: unknown exception\n"; }
        app->NotifyCrash();
        // No teardown: the frame is half done, and destroying it can crash before the logs are out.
        std::fflush(nullptr);
        std::_Exit(1);
    }
    ECHELON_PROFILE_END_SESSION(); // End runtime profiling session

    // Copy before teardown: the relaunch happens after the app (and logger) are gone.
    const bool relaunch = app->IsRelaunchRequested();
    const std::vector<std::string> relaunchArgs = app->GetRelaunchArgs();

    // ------ Shutdown ------ //
    BeginProfile("Shutdown", "profile_shutdown.json");
    ECHELON_LOG_TRACE("Deleting Application . . .");
    app.reset();
    ECHELON_PROFILE_END_SESSION(); // End shutdown profiling session

    // Tear the core logger down while spdlog's registry is still alive; letting
    // the global s_CoreLogger destruct at process exit crashes intermittently
    // (static-init-order fiasco with spdlog's registry singleton).
    SHUTDOWN_ECHELON_LOGGER()

    if (relaunch && !Echelon::OS::Relaunch(relaunchArgs))
        return 1;

    return 0;
}
