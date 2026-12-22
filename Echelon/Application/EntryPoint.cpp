#include "Echelon/Core/Base.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/Instrumentation/Instrumentation.hpp"
#include "Application.hpp"
#include "Echelon/Platform/OS.hpp"

#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    // ------ Startup ------ //
    ECHELON_PROFILE_BEGIN_SESSION("Startup", "profile_startup.json");
    INIT_ECHELON_LOGGER()

    ECHELON_LOG_TRACE("Creating Application . . .");
    Echelon::ApplicationCommandLineArgs args(argc, argv);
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
    ECHELON_PROFILE_BEGIN_SESSION("Runtime", "profile_runtime.json");
    ECHELON_LOG_TRACE("Running Application . . .");
    app->Run();
    ECHELON_PROFILE_END_SESSION(); // End runtime profiling session

    // Copy before teardown: the relaunch happens after the app (and logger) are gone.
    const bool relaunch = app->IsRelaunchRequested();
    const std::vector<std::string> relaunchArgs = app->GetRelaunchArgs();

    // ------ Shutdown ------ //
    ECHELON_PROFILE_BEGIN_SESSION("Shutdown", "profile_shutdown.json");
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
