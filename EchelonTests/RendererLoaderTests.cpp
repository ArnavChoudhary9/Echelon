#include <doctest.h>

#include "TempDir.hpp"

#include "Echelon/Renderer/RendererLoader.hpp"

#include <string>

using namespace Echelon;

namespace {
    /** @brief Load `library`, expect a refusal, and return the reason. */
    std::string RefusalOf(const fs::path& library) {
        RendererLoader loader;
        CHECK_FALSE(loader.Load(library));
        CHECK_FALSE(loader.IsLoaded());
        CHECK(loader.Get() == nullptr);
        loader.Unload();   // nothing to do
        CHECK_FALSE(loader.GetError().empty());
        // Whoever shows the reason names the library already.
        CHECK(loader.GetError().find(library.string()) == std::string::npos);
        return loader.GetError();
    }
}

TEST_CASE("RendererLoader: a missing file is refused with the system's reason") {
    TempDir dir;
    RefusalOf(dir.Path() / "libMissing.so");
}

TEST_CASE("RendererLoader: a file that is not a library is refused with the system's reason") {
    TempDir dir;
    RefusalOf(dir.Write("libText.so", "this is not a library"));
}

TEST_CASE("RendererLoader: a library without the plugin exports is refused, naming what is missing") {
    // The engine library itself: real, already loaded, and not a renderer.
    const fs::path name    = RendererLoader::ResolveLibraryPath("Echelon").filename();
    const fs::path library = RendererLoader::ExecutableDir().parent_path() / "Echelon" / name;
    REQUIRE(fs::exists(library));
    CHECK(RefusalOf(library).find("missing 'CreateRenderer' export") != std::string::npos);
}
