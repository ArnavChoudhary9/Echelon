#include <doctest.h>

#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Logger/Logger.hpp"

#include <chrono>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using namespace Echelon;

namespace {
    std::vector<LogEntry> Since(uint64_t seq) {
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(seq, entries);
        return entries;
    }

    void PushNumbers(int count) {
        for (int i = 0; i < count; ++i)
            LogBuffer::Get().Push(LogLevel::Info, "Test", std::to_string(i));
    }

    // The buffer is process-wide: always hand the default capacity back.
    struct CapacityGuard {
        ~CapacityGuard() { LogBuffer::Get().SetCapacity(5000); }
    };
}

TEST_CASE("LogBuffer: every entry gets the next sequence number") {
    auto& buffer = LogBuffer::Get();
    const uint64_t before = buffer.LatestSeq();
    PushNumbers(3);

    const auto entries = Since(before);
    REQUIRE(entries.size() == 3);
    for (size_t i = 0; i < entries.size(); ++i)
        CHECK(entries[i].Seq == before + 1 + i);
    CHECK(buffer.LatestSeq() == before + 3);
}

TEST_CASE("LogBuffer: Push stores every field") {
    const uint64_t before = LogBuffer::Get().LatestSeq();
    const auto start = std::chrono::system_clock::now();
    LogBuffer::Get().Push(LogLevel::Fatal, "Script", "raw {}", "game.as", 7);

    const auto entries = Since(before);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Level == LogLevel::Fatal);
    CHECK(entries[0].Source == "Script");
    CHECK(entries[0].Message == "raw {}");
    CHECK(entries[0].File == "game.as");
    CHECK(entries[0].Line == 7);
    CHECK(entries[0].Time >= start);
}

TEST_CASE("LogBuffer: ReadSince appends only newer entries and returns the newest seq") {
    const uint64_t before = LogBuffer::Get().LatestSeq();
    PushNumbers(5);

    std::vector<LogEntry> out(1);
    out[0].Message = "keep";
    CHECK(LogBuffer::Get().ReadSince(before + 3, out) == before + 5);
    REQUIRE(out.size() == 3);
    CHECK(out[0].Message == "keep");
    CHECK(out[1].Message == "3");
    CHECK(out[2].Message == "4");
}

TEST_CASE("LogBuffer: ReadSince at or past the newest seq reads nothing") {
    PushNumbers(1);
    const uint64_t latest = LogBuffer::Get().LatestSeq();
    std::vector<LogEntry> out;
    CHECK(LogBuffer::Get().ReadSince(latest, out) == latest);
    CHECK(LogBuffer::Get().ReadSince(latest + 99, out) == latest);
    CHECK(LogBuffer::Get().ReadSince(UINT64_MAX, out) == latest);
    CHECK(out.empty());
}

TEST_CASE("LogBuffer: keeps 5000 entries by default") {
    PushNumbers(5003);
    const auto entries = Since(0);
    REQUIRE(entries.size() == 5000);
    CHECK(entries.front().Message == "3");
    CHECK(entries.back().Message == "5002");
}

TEST_CASE("LogBuffer: a full buffer drops the oldest entries") {
    CapacityGuard guard;
    LogBuffer::Get().SetCapacity(10);
    PushNumbers(25);
    const auto entries = Since(0);
    REQUIRE(entries.size() == 10);
    CHECK(entries.front().Message == "15");
    CHECK(entries.back().Message == "24");
    CHECK(entries.back().Seq == LogBuffer::Get().LatestSeq());
}

TEST_CASE("LogBuffer: lowering the capacity trims at once, raising it restores nothing") {
    CapacityGuard guard;
    PushNumbers(20);
    LogBuffer::Get().SetCapacity(5);
    REQUIRE(Since(0).size() == 5);
    CHECK(Since(0).front().Message == "15");
    LogBuffer::Get().SetCapacity(100);
    CHECK(Since(0).size() == 5);
}

TEST_CASE("LogBuffer: with capacity 0 nothing is kept but numbering continues") {
    CapacityGuard guard;
    const uint64_t before = LogBuffer::Get().LatestSeq();
    LogBuffer::Get().SetCapacity(0);
    PushNumbers(2);
    CHECK(Since(0).empty());
    CHECK(LogBuffer::Get().LatestSeq() == before + 2);
}

TEST_CASE("LogBuffer sink: logger levels, name and message map to the entry") {
    Logger logger("LogBufferTests");
    logger.AddSink(LogBuffer::Get().GetSink());
    const uint64_t before = LogBuffer::Get().LatestSeq();
    logger.Trace("m");
    logger.Debug("m");
    logger.Info("m");
    logger.Warn("m");
    logger.Error("m");
    logger.Fatal("m");

    const auto entries = Since(before);
    const LogLevel levels[] = { LogLevel::Trace, LogLevel::Debug, LogLevel::Info,
                                LogLevel::Warn,  LogLevel::Error, LogLevel::Fatal };
    REQUIRE(entries.size() == std::size(levels));
    for (size_t i = 0; i < entries.size(); ++i) {
        CHECK(entries[i].Level == levels[i]);
        CHECK(entries[i].Source == "LogBufferTests");
        CHECK(entries[i].Message == "m");   // no pattern decoration
    }
}

TEST_CASE("LogBuffer sink: braces in an unformatted message are kept") {
    Logger logger("LogBufferTests");
    logger.AddSink(LogBuffer::Get().GetSink());
    const uint64_t before = LogBuffer::Get().LatestSeq();
    logger.Info("{not a format} {}");

    const auto entries = Since(before);
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].Message == "{not a format} {}");
}

TEST_CASE("LogBuffer sink: records file and line only when the logger knows them") {
    Logger logger("LogBufferTests");
    logger.AddSink(LogBuffer::Get().GetSink());
    const uint64_t before = LogBuffer::Get().LatestSeq();
    logger.Log(spdlog::source_loc{ "Some/File.cpp", 42, "Func" }, LogLevel::Info, "located");
    logger.Info("not located");

    const auto entries = Since(before);
    REQUIRE(entries.size() == 2);
    CHECK(entries[0].File == "Some/File.cpp");
    CHECK(entries[0].Line == 42);
    CHECK(entries[1].File.empty());
    CHECK(entries[1].Line == 0);
}

TEST_CASE("LogBuffer sink: two threads log through it without losing or reordering lines") {
    constexpr int perThread = 2000;   // both together stay under the default capacity
    Logger logger("LogBufferTests");
    logger.AddSink(LogBuffer::Get().GetSink());
    const uint64_t before = LogBuffer::Get().LatestSeq();

    const auto work = [&](const char* prefix) {
        for (int i = 0; i < perThread; ++i)
            logger.Info("{}{}", prefix, i);
    };
    std::thread a(work, "a"), b(work, "b");
    a.join();
    b.join();

    const auto entries = Since(before);
    REQUIRE(entries.size() == 2 * perThread);
    int  nextA = 0, nextB = 0;
    bool contiguous = true, ordered = true;
    for (size_t i = 0; i < entries.size(); ++i) {
        const std::string& message = entries[i].Message;
        int& next = message[0] == 'a' ? nextA : nextB;
        contiguous &= entries[i].Seq == before + 1 + i;
        ordered    &= message.substr(1) == std::to_string(next++);
    }
    CHECK(contiguous);
    CHECK(ordered);
    CHECK(nextA == perThread);
    CHECK(nextB == perThread);
}
