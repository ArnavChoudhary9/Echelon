#pragma once

/**
 * @file LogBuffer.hpp
 * @brief In-memory, thread-safe ring buffer of log entries, fed by a spdlog sink.
 *
 * Any Logger that adds GetSink() shows up in the editor's Console as a new source
 * (logger name). Readers poll with ReadSince() on the main thread; the sink itself
 * may run on any thread that logs, so it never calls back into UI or the EventBus.
 *
 * See docs/internal/src/plans/debug-console.md.
 */

#include "Echelon/Core/Base.hpp"
#include "Echelon/Logger/Sink.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace Echelon {

    enum class LogLevel : uint8_t { Trace, Debug, Info, Warn, Error, Fatal };

    struct LogEntry {
        uint64_t    Seq = 0;          ///< monotonically increasing, never reused
        LogLevel    Level = LogLevel::Info;
        std::chrono::system_clock::time_point Time;
        std::string Source;           ///< logger name: "ECHELON", "RAY", app name, later "Script"
        std::string Message;          ///< payload only, no pattern decoration
        std::string File;             ///< repo-relative, empty when unknown
        int         Line = 0;
    };

    class LogBuffer {
    public:
        /** @brief The single process-wide buffer (defined in a .cpp: one instance across .so/.dll). */
        static LogBuffer& Get();

        /** @brief spdlog sink to add to any Logger to route its output here. */
        Ref<Sink> GetSink();

        /** @brief Inject an entry directly (console echo, future script output without spdlog). */
        void Push(LogLevel level, std::string source, std::string message,
                  std::string file = {}, int line = 0);

        /** @brief Append every entry with Seq > afterSeq to `out`; returns the newest Seq. */
        uint64_t ReadSince(uint64_t afterSeq, std::vector<LogEntry>& out) const;

        /** @brief Newest Seq stored so far (0 when empty). */
        uint64_t LatestSeq() const;

        /** @brief Maximum entries kept (default 5000); the oldest are dropped first. */
        void SetCapacity(size_t capacity);
    };

} // namespace Echelon
