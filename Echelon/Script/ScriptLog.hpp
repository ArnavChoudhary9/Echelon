#pragma once

/**
 * @file ScriptLog.hpp
 * @brief Core/Log.hpp for the script host's own messages: Dist compiles the log macros out, but script
 *        errors must still reach the host. Include it from .cpp files only, after the other headers.
 */

#include "Core/Log.hpp"

#ifdef ECHELON_DIST
    #include "Logger/LogBuffer.hpp"
    #include "spdlog/fmt/fmt.h"
    #undef ECHELON_LOG_WARN
    #undef ECHELON_LOG_ERROR
    #define ECHELON_LOG_WARN(...)  ::Echelon::LogBuffer::Get().Push(::Echelon::LogLevel::Warn, "Script", fmt::format(__VA_ARGS__))
    #define ECHELON_LOG_ERROR(...) ::Echelon::LogBuffer::Get().Push(::Echelon::LogLevel::Error, "Script", fmt::format(__VA_ARGS__))
#endif
