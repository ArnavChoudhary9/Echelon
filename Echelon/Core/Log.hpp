#pragma once

// Logging is active in Debug and Release builds.
// In Dist builds (ECHELON_DIST) all macros become no-ops so the logger and
// its spdlog dependency are compiled out entirely — zero overhead in shipped games.
#ifndef ECHELON_DIST

    #include "Echelon/Logger/Logger.hpp"
    #include "Echelon/Core/Base.hpp"
    #include "Echelon/Platform/OS.hpp"

    namespace Echelon {
        // Inline variable: one shared instance across all TUs and shared libs.
        inline Ref<Logger> s_CoreLogger;

        // Named after the executable (the application has no name yet), so that the editor and
        // the runner don't truncate each other's log.
        inline fs::path EngineLogFile() {
            return OS::GetUserStateDir() / ("ECHELON-" + OS::ExecutablePath().filename().string() + ".log");
        }
    }

    #define INIT_ECHELON_LOGGER() \
        ::Echelon::s_CoreLogger = ::Echelon::CreateRef<::Echelon::Logger>("ECHELON"); \
        ::Echelon::s_CoreLogger->AddSink(::Echelon::ConsoleSink); \
        ::Echelon::s_CoreLogger->AddSink(::Echelon::FileSink(::Echelon::EngineLogFile())); \
        ::Echelon::s_CoreLogger->AddSink(::Echelon::LogBuffer::Get().GetSink());

    // Release the core logger deterministically before the program exits.
    // s_CoreLogger is a global; if it were allowed to destruct during static
    // teardown it would call spdlog::drop() after spdlog's own registry singleton
    // is already gone (static-init-order fiasco) — an intermittent crash on exit.
    // Resetting it here, while the registry is still alive, makes teardown safe.
    #define SHUTDOWN_ECHELON_LOGGER() ::Echelon::s_CoreLogger.reset();

    #define ECHELON_LOG(level, ...) do { \
        if (::Echelon::s_CoreLogger) \
            ::Echelon::s_CoreLogger->Log(spdlog::source_loc{__FILE__, __LINE__, __func__}, level, __VA_ARGS__); \
    } while(0)

    #define ECHELON_LOG_TRACE(...) ECHELON_LOG(::Echelon::LogLevel::Trace, __VA_ARGS__)
    #define ECHELON_LOG_INFO(...)  ECHELON_LOG(::Echelon::LogLevel::Info, __VA_ARGS__)
    #define ECHELON_LOG_DEBUG(...) ECHELON_LOG(::Echelon::LogLevel::Debug, __VA_ARGS__)
    #define ECHELON_LOG_WARN(...)  ECHELON_LOG(::Echelon::LogLevel::Warn, __VA_ARGS__)
    #define ECHELON_LOG_ERROR(...) ECHELON_LOG(::Echelon::LogLevel::Error, __VA_ARGS__)
    #define ECHELON_LOG_FATAL(...) ECHELON_LOG(::Echelon::LogLevel::Fatal, __VA_ARGS__)

#else // ECHELON_DIST — all logging compiled out

    #define INIT_ECHELON_LOGGER()
    #define SHUTDOWN_ECHELON_LOGGER()
    #define ECHELON_LOG_TRACE(...)
    #define ECHELON_LOG_INFO(...)
    #define ECHELON_LOG_DEBUG(...)
    #define ECHELON_LOG_WARN(...)
    #define ECHELON_LOG_ERROR(...)
    #define ECHELON_LOG_FATAL(...)

#endif // ECHELON_DIST
