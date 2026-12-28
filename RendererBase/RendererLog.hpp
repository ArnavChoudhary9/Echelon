#pragma once

/**
 * @file RendererLog.hpp
 * @brief The plugin's own logger: same sinks and level as the core logger, but tagged
 *        with the renderer's name. One per plugin, since each links its own copy.
 *
 * It exists only between BaseRenderer::Init and Shutdown, so nothing outlives the
 * plugin or spdlog's registry. Outside that window the macros use the core logger.
 */

#include "Echelon/Core/Log.hpp"

#ifndef ECHELON_DIST

    namespace Echelon {
        inline Ref<Logger> s_RendererLogger;

        inline Logger* GetRendererLogger() { return s_RendererLogger ? s_RendererLogger.get() : s_CoreLogger.get(); }
    }

    #define INIT_RENDERER_LOGGER(tag) do { \
        if (::Echelon::s_CoreLogger) { \
            ::Echelon::s_RendererLogger = ::Echelon::CreateRef<::Echelon::Logger>(tag); \
            ::Echelon::s_RendererLogger->AddSinksFrom(*::Echelon::s_CoreLogger); \
            ::Echelon::s_RendererLogger->CopyLevelFrom(*::Echelon::s_CoreLogger); \
        } \
    } while(0)

    #define SHUTDOWN_RENDERER_LOGGER() ::Echelon::s_RendererLogger.reset()

    #define RENDERER_LOG(level, ...) do { \
        if (auto* rendererLogger = ::Echelon::GetRendererLogger()) \
            rendererLogger->Log(spdlog::source_loc{__FILE__, __LINE__, __func__}, level, __VA_ARGS__); \
    } while(0)

    #define RENDERER_LOG_TRACE(...) RENDERER_LOG(::Echelon::LogLevel::Trace, __VA_ARGS__)
    #define RENDERER_LOG_INFO(...)  RENDERER_LOG(::Echelon::LogLevel::Info, __VA_ARGS__)
    #define RENDERER_LOG_DEBUG(...) RENDERER_LOG(::Echelon::LogLevel::Debug, __VA_ARGS__)
    #define RENDERER_LOG_WARN(...)  RENDERER_LOG(::Echelon::LogLevel::Warn, __VA_ARGS__)
    #define RENDERER_LOG_ERROR(...) RENDERER_LOG(::Echelon::LogLevel::Error, __VA_ARGS__)
    #define RENDERER_LOG_FATAL(...) RENDERER_LOG(::Echelon::LogLevel::Fatal, __VA_ARGS__)

#else // ECHELON_DIST — all logging compiled out

    #define INIT_RENDERER_LOGGER(tag)
    #define SHUTDOWN_RENDERER_LOGGER()
    #define RENDERER_LOG_TRACE(...)
    #define RENDERER_LOG_INFO(...)
    #define RENDERER_LOG_DEBUG(...)
    #define RENDERER_LOG_WARN(...)
    #define RENDERER_LOG_ERROR(...)
    #define RENDERER_LOG_FATAL(...)

#endif // ECHELON_DIST
