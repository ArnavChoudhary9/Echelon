#include "LogBuffer.hpp"

#include "spdlog/sinks/null_sink.h"

// CONTRACT STUB (work package 0): compiles and links, stores nothing.
// Replaced by feat/log-capture.

namespace Echelon {

    LogBuffer& LogBuffer::Get() {
        static LogBuffer s_Instance;
        return s_Instance;
    }

    Ref<Sink> LogBuffer::GetSink() {
        static Ref<Sink> s_Sink = CreateRef<Sink>(CreateRef<spdlog::sinks::null_sink_mt>());
        return s_Sink;
    }

    void LogBuffer::Push(LogLevel, std::string, std::string, std::string, int) {}

    uint64_t LogBuffer::ReadSince(uint64_t afterSeq, std::vector<LogEntry>&) const { return afterSeq; }

    uint64_t LogBuffer::LatestSeq() const { return 0; }

    void LogBuffer::SetCapacity(size_t) {}

} // namespace Echelon
