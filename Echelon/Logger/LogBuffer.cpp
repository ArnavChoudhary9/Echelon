#include "LogBuffer.hpp"

#include "spdlog/sinks/base_sink.h"

#include <algorithm>
#include <utility>

namespace Echelon {

    // LogLevel mirrors spdlog's order, so levels convert with a cast.
    static_assert(static_cast<int>(LogLevel::Trace) == spdlog::level::trace);
    static_assert(static_cast<int>(LogLevel::Fatal) == spdlog::level::critical);

    class LogBuffer::BufferSink : public spdlog::sinks::base_sink<std::mutex> {
    public:
        explicit BufferSink(LogBuffer& buffer) : m_Buffer(buffer) {}

    protected:
        void sink_it_(const spdlog::details::log_msg& msg) override {
            LogEntry entry;
            entry.Level   = static_cast<LogLevel>(std::min(msg.level, spdlog::level::critical));
            entry.Time    = msg.time;
            entry.Source  = std::string(msg.logger_name.data(), msg.logger_name.size());
            entry.Message = std::string(msg.payload.data(), msg.payload.size());
            // Copied, never kept as a pointer: __FILE__ may live in an unloadable renderer plugin.
            if (!msg.source.empty()) {
                entry.File = msg.source.filename;
                entry.Line = msg.source.line;
            }
            m_Buffer.Append(std::move(entry));
        }

        void flush_() override {}

    private:
        LogBuffer& m_Buffer;
    };

    LogBuffer::LogBuffer()
        : m_Sink(CreateRef<Sink>(CreateRef<BufferSink>(*this))) {}

    LogBuffer& LogBuffer::Get() {
        // Never destroyed: loggers and threads may still log during static teardown.
        static LogBuffer* s_Instance = new LogBuffer();
        return *s_Instance;
    }

    Ref<Sink> LogBuffer::GetSink() { return m_Sink; }

    void LogBuffer::Push(LogLevel level, std::string source, std::string message,
                         std::string file, int line) {
        LogEntry entry;
        entry.Level   = level;
        entry.Time    = std::chrono::system_clock::now();
        entry.Source  = std::move(source);
        entry.Message = std::move(message);
        entry.File    = std::move(file);
        entry.Line    = line;
        Append(std::move(entry));
    }

    uint64_t LogBuffer::ReadSince(uint64_t afterSeq, std::vector<LogEntry>& out) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (afterSeq < m_LastSeq) {
            const uint64_t fresh = std::min<uint64_t>(m_LastSeq - afterSeq, m_Entries.size());
            out.insert(out.end(), m_Entries.end() - static_cast<std::ptrdiff_t>(fresh), m_Entries.end());
        }
        return m_LastSeq;
    }

    uint64_t LogBuffer::LatestSeq() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_LastSeq;
    }

    void LogBuffer::SetCapacity(size_t capacity) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Capacity = capacity;
        Trim();
    }

    void LogBuffer::Append(LogEntry&& entry) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        entry.Seq = m_LastSeq + 1;
        m_Entries.push_back(std::move(entry));
        ++m_LastSeq;
        Trim();
    }

    void LogBuffer::Trim() {
        while (m_Entries.size() > m_Capacity)
            m_Entries.pop_front();
    }

} // namespace Echelon
