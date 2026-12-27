#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Renderer/RendererLoader.hpp"

#include <string>
#include <vector>

using namespace Echelon;

namespace {
    /** @brief Load `library`, expect a refusal, and return the one error it logged (empty in Dist). */
    std::string RefusalOf(const fs::path& library) {
        const uint64_t before = LogBuffer::Get().LatestSeq();
        RendererLoader loader;
        CHECK_FALSE(loader.Load(library));
        CHECK_FALSE(loader.IsLoaded());
        CHECK(loader.Get() == nullptr);
        loader.Unload();   // nothing to do, and nothing to log

        std::string error;
#ifndef ECHELON_DIST
        std::vector<LogEntry> entries;
        LogBuffer::Get().ReadSince(before, entries);
        REQUIRE(entries.size() == 2);   // "Loading renderer plugin", then the error
        CHECK(entries[1].Level == LogLevel::Error);
        CHECK(entries[1].Message.find(library.string()) != std::string::npos);
        error = entries[1].Message;
#else
        (void)before;
#endif
        return error;
    }

    /** @brief The part of a "Failed to load <path>: <reason>" message after the path. */
    std::string ReasonAfter(const std::string& error, const fs::path& library) {
        const std::string prefix = "Failed to load " + library.string() + ": ";
        const size_t at = error.find(prefix);
        return at == std::string::npos ? "" : error.substr(at + prefix.size());
    }
}

TEST_CASE("RendererLoader: a missing file is refused with the system's reason") {
    TempDir dir;
    const fs::path library = dir.Path() / "libMissing.so";
    [[maybe_unused]] const std::string error = RefusalOf(library);
#ifndef ECHELON_DIST
    CHECK_FALSE(ReasonAfter(error, library).empty());
#endif
}

TEST_CASE("RendererLoader: a file that is not a library is refused with the system's reason") {
    TempDir dir;
    const fs::path library = dir.Write("libText.so", "this is not a library");
    [[maybe_unused]] const std::string error = RefusalOf(library);
#ifndef ECHELON_DIST
    CHECK_FALSE(ReasonAfter(error, library).empty());
#endif
}

TEST_CASE("RendererLoader: a library without the plugin exports is refused, naming what is missing") {
    // The engine library itself: real, already loaded, and not a renderer.
    const fs::path name    = RendererLoader::ResolveLibraryPath("Echelon").filename();
    const fs::path library = RendererLoader::ExecutableDir().parent_path() / "Echelon" / name;
    REQUIRE(fs::exists(library));
    [[maybe_unused]] const std::string error = RefusalOf(library);
#ifndef ECHELON_DIST
    CHECK(error.find("missing 'CreateRenderer' export") != std::string::npos);
#endif
}
