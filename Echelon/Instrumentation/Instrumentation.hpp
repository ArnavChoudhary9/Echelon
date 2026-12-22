#pragma once

#include "Echelon/Core/Base.hpp"
#include "Echelon/Core/Log.hpp"
#include <atomic>
#include <chrono>
#include <string>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <thread>
#include <mutex>
#include <iomanip>

namespace Echelon {
	using FloatingPointMicroseconds = std::chrono::duration<double, std::micro>;

    /**
     * @brief Represents the result of a profiling session.
     */
    struct ProfileResult {
        std::string Name;

        FloatingPointMicroseconds Start;
        FloatingPointMicroseconds End;
        std::thread::id ThreadID;
    };

    /**
     * @brief Represents a profiling session.
     */
    struct InstrumentationSession {
        std::string Name;
    };

    /**
    * @brief Manages instrumentation sessions and writes profiling data to a file.
    */
    class Instrumentor {
    public:
		Instrumentor(const Instrumentor&) = delete;
		Instrumentor(Instrumentor&&) = delete;

        static constexpr size_t DefaultMaxBytes = 100'000'000;

        /** @brief Record into `filepath` until EndSession(), or until the file reaches `maxBytes`. */
        void BeginSession(const std::string& name, const fs::path& filepath = "results.json",
                          size_t maxBytes = DefaultMaxBytes) {
            std::lock_guard lock(m_Mutex);
            if (m_CurrentSession) {
                // If there is already a current session, then close it before beginning new one.
                // Subsequent profiling output meant for the original session will end up in the
                // newly opened session instead.  That's better than having badly formatted
                // profiling output.
                ECHELON_LOG_ERROR("Instrumentor::BeginSession('{0}') when session '{1}' already open.", name, m_CurrentSession->Name);
                InternalEndSession();
            }
            m_OutputStream.open(filepath);

            if (m_OutputStream.is_open()) {
                m_CurrentSession = new InstrumentationSession{ name };
                m_BytesLeft = maxBytes;
                WriteHeader();
                m_Recording = true;
            } else {
                ECHELON_LOG_ERROR("Instrumentor could not open results file '{0}'.", filepath.string());
            }
        }

        void EndSession() {
			std::lock_guard lock(m_Mutex);
			InternalEndSession();
		}

        void WriteProfile(const ProfileResult& result) {
            if (!m_Recording.load(std::memory_order_relaxed)) return;

            std::stringstream json;

            std::string name = result.Name;
            std::replace(name.begin(), name.end(), '"', '\'');

            json << std::setprecision(3) << std::fixed;
            json << ",{";
            json << "\"cat\":\"function\",";
            json << "\"dur\":" << (result.End - result.Start).count() << ',';
            json << "\"name\":\"" << name << "\",";
            json << "\"ph\":\"X\",";
            json << "\"pid\":0,";
            json << "\"tid\":" << std::hash<std::thread::id>{}(result.ThreadID) << ",";
            json << "\"ts\":" << result.Start.count();
            json << "}";

            const std::string event = json.str();

            std::unique_lock lock(m_Mutex);
            if (!m_CurrentSession) return;
            if (event.size() <= m_BytesLeft) {
                m_BytesLeft -= event.size();
                m_OutputStream << event;
                m_OutputStream.flush();
                return;
            }
            const std::string session = m_CurrentSession->Name;
            InternalEndSession();
            lock.unlock();   // never call the logger with the lock held
            ECHELON_LOG_WARN("Profiling session '{0}' reached its size limit; recording stopped.", session);
        }

        static Instrumentor& Get() {
            static Instrumentor instance;
            return instance;
        }

    private:
        Instrumentor() : m_CurrentSession(nullptr) {}
        ~Instrumentor() { EndSession(); }

        void WriteHeader() {
            m_OutputStream << "{\"otherData\": {},\"traceEvents\":[{}";
            m_OutputStream.flush();
        }

        void WriteFooter() {
            m_OutputStream << "]}";
            m_OutputStream.flush();
        }

        void InternalEndSession() {
            if (m_CurrentSession) {
                m_Recording = false;
                WriteFooter();
                m_OutputStream.close();
                delete m_CurrentSession;
                m_CurrentSession = nullptr;
            }
        }
        
	private:
		std::mutex m_Mutex;
		InstrumentationSession* m_CurrentSession;
		std::ofstream m_OutputStream;
		size_t m_BytesLeft = 0;
		std::atomic<bool> m_Recording{ false };
    };

    class InstrumentationTimer {
    public:
        InstrumentationTimer(const char* name)
            : m_Name(name), m_Stopped(false) {
            m_StartTimepoint = std::chrono::steady_clock::now();
        }

        ~InstrumentationTimer() {
            if (!m_Stopped)
                Stop();
        }

        void Stop() {
            auto endTimepoint = std::chrono::steady_clock::now();
            auto highResStart = FloatingPointMicroseconds{ m_StartTimepoint.time_since_epoch() };
            auto highResEnd = FloatingPointMicroseconds{ endTimepoint.time_since_epoch() };

            Instrumentor::Get().WriteProfile({ m_Name, highResStart, highResEnd, std::this_thread::get_id() });

            m_Stopped = true;
        }

	private:
		const char* m_Name;
		std::chrono::time_point<std::chrono::steady_clock> m_StartTimepoint;
		bool m_Stopped;
    };

    namespace InstrumentorUtils {
        template <size_t N>
        struct ChangeResult {
            char Data[N];
        };

        template <size_t N, size_t K>
        constexpr auto CleanupOutputString(const char(&expr)[N], const char(&remove)[K]) {
            ChangeResult<N> result = {};

            size_t srcIndex = 0;
            size_t dstIndex = 0;
            while (srcIndex < N) {
                size_t matchIndex = 0;
                while (matchIndex < K - 1 && srcIndex + matchIndex < N - 1 && expr[srcIndex + matchIndex] == remove[matchIndex])
                    matchIndex++;
                if (matchIndex == K - 1)
                    srcIndex += matchIndex;
                result.Data[dstIndex++] = expr[srcIndex] == '"' ? '\'' : expr[srcIndex];
                srcIndex++;
            }
            return result;
        }
    }
}

// ECHELON_PROFILE is injected by the build system via premake defines:
//   Debug / Release : ECHELON_PROFILE=1  (profiling on)
//   Dist            : not defined         (defaults to 0 — compiled out)
// Override manually only for targeted investigations; never commit ECHELON_PROFILE=1 hardcoded.
#ifndef ECHELON_PROFILE
#   define ECHELON_PROFILE 0
#endif

#if ECHELON_PROFILE
    // Resolve which function signature macro will be used. Note that this only
	// is resolved when the (pre)compiler starts, so the syntax highlighting
	// could mark the wrong one in your editor!
	#if defined(__GNUC__) || (defined(__MWERKS__) && (__MWERKS__ >= 0x3000)) || (defined(__ICC) && (__ICC >= 600)) || defined(__ghs__)
		#define ECHELON_FUNC_SIG __PRETTY_FUNCTION__
	#elif defined(__DMC__) && (__DMC__ >= 0x810)
		#define ECHELON_FUNC_SIG __PRETTY_FUNCTION__
	#elif (defined(__FUNCSIG__) || (_MSC_VER))
		#define ECHELON_FUNC_SIG __FUNCSIG__
	#elif (defined(__INTEL_COMPILER) && (__INTEL_COMPILER >= 600)) || (defined(__IBMCPP__) && (__IBMCPP__ >= 500))
		#define ECHELON_FUNC_SIG __FUNCTION__
	#elif defined(__BORLANDC__) && (__BORLANDC__ >= 0x550)
		#define ECHELON_FUNC_SIG __FUNC__
	#elif defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901)
		#define ECHELON_FUNC_SIG __func__
	#elif defined(__cplusplus) && (__cplusplus >= 201103)
		#define ECHELON_FUNC_SIG __func__
	#else
		#define ECHELON_FUNC_SIG "ECHELON_FUNC_SIG unknown!"
	#endif
    
    #define ECHELON_PROFILE_BEGIN_SESSION(name, filepath) ::Echelon::Instrumentor::Get().BeginSession(name, filepath)
	#define ECHELON_PROFILE_END_SESSION() ::Echelon::Instrumentor::Get().EndSession()
	#define ECHELON_PROFILE_SCOPE_LINE2(name, line) constexpr auto fixedName##line = ::Echelon::InstrumentorUtils::CleanupOutputString(name, "__cdecl ");\
											   ::Echelon::InstrumentationTimer timer##line(fixedName##line.Data)
	#define ECHELON_PROFILE_SCOPE_LINE(name, line) ECHELON_PROFILE_SCOPE_LINE2(name, line)
	#define ECHELON_PROFILE_SCOPE(name) ECHELON_PROFILE_SCOPE_LINE(name, __LINE__)
	#define ECHELON_PROFILE_FUNCTION() ECHELON_PROFILE_SCOPE(ECHELON_FUNC_SIG)
#else
	#define ECHELON_PROFILE_BEGIN_SESSION(name, filepath)
	#define ECHELON_PROFILE_END_SESSION()
	#define ECHELON_PROFILE_SCOPE(name)
	#define ECHELON_PROFILE_FUNCTION()
#endif
