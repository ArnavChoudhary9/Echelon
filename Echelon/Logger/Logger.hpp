#pragma once

#include "Echelon/Core/Base.hpp"

#include "spdlog/spdlog.h"
#include "spdlog/fmt/fmt.h"  // for fmt::runtime
#include "LogBuffer.hpp"
#include "Sink.hpp"
#include <string>
#include <utility> // for std::forward

namespace Echelon {
    /**
     * @brief Logger class for logging messages with various severity levels.
     * 
     */
    class Logger {
    public:
        /**
         * @brief Construct a new Logger object
         * 
         * @param name The name of the logger.
         */
        Logger(const std::string&);
        ~Logger();

        // Logs the message raw, so literal braces are safe.
        void Log(spdlog::source_loc, LogLevel, const std::string&) const;

        // Formats at runtime. `loc` is recorded with the entry; {} means unknown.
        template<typename... Args>
        void Log(spdlog::source_loc loc, LogLevel level, const std::string& fmt, Args&&... args) const {
            m_Logger->log(loc, static_cast<spdlog::level::level_enum>(level), fmt::runtime(fmt), std::forward<Args>(args)...);
        }

        void Trace (const std::string&) const;
        void Info  (const std::string&) const;
        void Debug (const std::string&) const;
        void Warn  (const std::string&) const;
        void Error (const std::string&) const;
        void Fatal (const std::string&) const;

        // Formatting overloads (runtime-checked)
        template<typename... Args>
        void Trace(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Trace, fmt, std::forward<Args>(args)...); }

        template<typename... Args>
        void Info(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Info, fmt, std::forward<Args>(args)...); }

        template<typename... Args>
        void Debug(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Debug, fmt, std::forward<Args>(args)...); }

        template<typename... Args>
        void Warn(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Warn, fmt, std::forward<Args>(args)...); }

        template<typename... Args>
        void Error(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Error, fmt, std::forward<Args>(args)...); }

        template<typename... Args>
        void Fatal(const std::string& fmt, Args&&... args) const { Log({}, LogLevel::Fatal, fmt, std::forward<Args>(args)...); }

        void AddSink(const Ref<Sink>&);

        /** @brief Also write to every sink `other` has (e.g. one shared log file). */
        void AddSinksFrom(const Logger& other);

        /** @brief Record from the same level as `other` (a new logger starts at trace). */
        void CopyLevelFrom(const Logger& other);

    private:
        std::string m_Name;
        Ref<spdlog::logger> m_Logger;
        bool m_Owns = false;   ///< true only if THIS instance registered m_Name with spdlog
    };
}
