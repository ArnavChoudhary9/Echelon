#include "Logger.hpp"

using namespace Echelon;

#define SPDLOG_PATTERN_DEFAULT "%^[%H:%M:%S] [%n] %v [%l]%$"

Logger::Logger(const std::string& name) : m_Name(name) {
    m_Logger = spdlog::get(name);
    if (!m_Logger) {
        m_Logger = CreateRef<spdlog::logger>(name, spdlog::sinks_init_list{});
        m_Logger->set_level(spdlog::level::trace);
        m_Logger->flush_on(spdlog::level::trace);
        m_Logger->set_pattern(SPDLOG_PATTERN_DEFAULT);

        // Register the logger with spdlog
        spdlog::register_logger(m_Logger);
        m_Owns = true;   // only the registering instance may drop it
    }
}

Logger::~Logger() {
    // Drop from the registry only if we registered it — otherwise a second Logger
    // sharing this name would yank the entry out from under the first one.
    if (m_Owns)
        spdlog::drop(m_Name);
}

void Logger::Log(spdlog::source_loc loc, LogLevel level, const std::string& message) const {
    m_Logger->log(loc, static_cast<spdlog::level::level_enum>(level), spdlog::string_view_t(message));
}

void Logger::Trace (const std::string& message) const { Log({}, LogLevel::Trace, message); }
void Logger::Info  (const std::string& message) const { Log({}, LogLevel::Info,  message); }
void Logger::Debug (const std::string& message) const { Log({}, LogLevel::Debug, message); }
void Logger::Warn  (const std::string& message) const { Log({}, LogLevel::Warn,  message); }
void Logger::Error (const std::string& message) const { Log({}, LogLevel::Error, message); }
void Logger::Fatal (const std::string& message) const { Log({}, LogLevel::Fatal, message); }

void Logger::AddSink(const Ref<Sink>& sink) {
    sink->set_pattern(SPDLOG_PATTERN_DEFAULT);
    m_Logger->sinks().push_back(sink->GetSink());
}

void Logger::AddSinksFrom(const Logger& other) {
    const auto& sinks = other.m_Logger->sinks();
    m_Logger->sinks().insert(m_Logger->sinks().end(), sinks.begin(), sinks.end());
}

void Logger::CopyLevelFrom(const Logger& other) {
    m_Logger->set_level(other.m_Logger->level());
}
