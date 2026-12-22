#pragma once

/**
 * @file RayLog.hpp
 * @brief Ray's own logger: same sinks and level as the core logger, but tagged [RAY].
 *
 * It exists only between RayRenderer::Init and Shutdown, so nothing outlives the
 * plugin or spdlog's registry. Outside that window the macros use the core logger.
 */

#include "Echelon/Core/Log.hpp"

#ifndef ECHELON_DIST

    namespace Echelon {
        inline Ref<Logger> s_RayLogger;

        inline Logger* GetRayLogger() { return s_RayLogger ? s_RayLogger.get() : s_CoreLogger.get(); }
    }

    #define INIT_RAY_LOGGER() do { \
        if (::Echelon::s_CoreLogger) { \
            ::Echelon::s_RayLogger = ::Echelon::CreateRef<::Echelon::Logger>("RAY"); \
            ::Echelon::s_RayLogger->AddSinksFrom(*::Echelon::s_CoreLogger); \
            ::Echelon::s_RayLogger->CopyLevelFrom(*::Echelon::s_CoreLogger); \
        } \
    } while(0)

    #define SHUTDOWN_RAY_LOGGER() ::Echelon::s_RayLogger.reset()

    #define RAY_LOG(level, ...) do { \
        if (auto* rayLogger = ::Echelon::GetRayLogger()) \
            rayLogger->Log(spdlog::source_loc{__FILE__, __LINE__, __func__}, level, __VA_ARGS__); \
    } while(0)

    #define RAY_LOG_TRACE(...) RAY_LOG(::Echelon::LogLevel::Trace, __VA_ARGS__)
    #define RAY_LOG_INFO(...)  RAY_LOG(::Echelon::LogLevel::Info, __VA_ARGS__)
    #define RAY_LOG_DEBUG(...) RAY_LOG(::Echelon::LogLevel::Debug, __VA_ARGS__)
    #define RAY_LOG_WARN(...)  RAY_LOG(::Echelon::LogLevel::Warn, __VA_ARGS__)
    #define RAY_LOG_ERROR(...) RAY_LOG(::Echelon::LogLevel::Error, __VA_ARGS__)
    #define RAY_LOG_FATAL(...) RAY_LOG(::Echelon::LogLevel::Fatal, __VA_ARGS__)

#else // ECHELON_DIST — all logging compiled out

    #define INIT_RAY_LOGGER()
    #define SHUTDOWN_RAY_LOGGER()
    #define RAY_LOG_TRACE(...)
    #define RAY_LOG_INFO(...)
    #define RAY_LOG_DEBUG(...)
    #define RAY_LOG_WARN(...)
    #define RAY_LOG_ERROR(...)
    #define RAY_LOG_FATAL(...)

#endif // ECHELON_DIST
