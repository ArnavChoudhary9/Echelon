#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Instrumentation/Instrumentation.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Platform/FileWatcher.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <thread>
#include <vector>

using namespace Echelon;

TEST_CASE("Instrumentor: recording stops at the size limit and leaves a valid file") {
    TempDir dir;
    const fs::path file = dir.Path() / "profile.json";
    constexpr size_t limit = 20'000;
    auto& profiler = Instrumentor::Get();
    const uint64_t before = LogBuffer::Get().LatestSeq();

    profiler.BeginSession("Capped", file, limit);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; t++)
        threads.emplace_back([] { for (int i = 0; i < 500; i++) InstrumentationTimer timer("scope"); });
    for (auto& thread : threads) thread.join();
    // Checked before EndSession(): the file must already be complete.
    CHECK(fs::file_size(file) > limit / 2);
    CHECK(fs::file_size(file) < limit + 100);
    CHECK(YAML::LoadFile(file.string())["traceEvents"].size() > 10);   // JSON is a subset of YAML
    profiler.EndSession();

#ifndef ECHELON_DIST
    std::vector<LogEntry> entries;
    LogBuffer::Get().ReadSince(before, entries);
    CHECK(std::count_if(entries.begin(), entries.end(), [](const LogEntry& e) {
        return e.Message.find("'Capped' reached its size limit") != std::string::npos;
    }) == 1);
#else
    (void)before;
#endif

    // The limit is per session: the next one records again.
    const fs::path next = dir.Path() / "next.json";
    profiler.BeginSession("Next", next);
    { InstrumentationTimer timer("scope"); }
    profiler.EndSession();
    CHECK(YAML::LoadFile(next.string())["traceEvents"].size() == 2);
}

#ifdef ECHELON_PLATFORM_LINUX
static bool WaitForChange(FileWatcher& watcher, const fs::path& file) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        const auto changed = watcher.Poll();
        if (std::find(changed.begin(), changed.end(), file) != changed.end()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

TEST_CASE("FileWatcher: a deleted and recreated folder is watched again") {
    TempDir dir;
    const fs::path a = dir.Write("Assets/a.txt", "1");
    const fs::path b = dir.Path() / "Assets/b.txt";
    const fs::path marker = dir.Write("Other/marker.txt", "1");

    FileWatcher watcher;
    watcher.Start();
    watcher.Watch(a);
    watcher.Watch(marker);

    fs::remove_all(a.parent_path());
    // Events arrive in order, so once the marker is reported the deletion was handled too.
    dir.Write("Other/marker.txt", "2");
    REQUIRE(WaitForChange(watcher, marker));

    // Files added and removed while the folder is gone keep the count right.
    watcher.Watch(b);
    watcher.Unwatch(a);

    dir.Write("Assets/a.txt", "2");
    REQUIRE(WaitForChange(watcher, a));   // written before or after the new watch
    dir.Write("Assets/b.txt", "1");
    CHECK(WaitForChange(watcher, b));     // seen by the new watch itself

    fs::remove_all(a.parent_path());
    dir.Write("Assets/a.txt", "3");       // back before the watcher noticed
    CHECK(WaitForChange(watcher, a));
}
#endif
