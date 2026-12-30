#include <doctest.h>

#include "Echelon/Core/Base.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "PreviewCache.hpp"

#include <string>

namespace {
    PreviewStamp Stamp(uintmax_t size) { PreviewStamp s; s.Size = size; return s; }
}

TEST_CASE("Preview cache: asks once per state of a file, also when nothing could be made") {
    PreviewCache cache(8);
    bool wanted = false;
    cache.Get("a.png", Stamp(1), wanted);
    CHECK(wanted);
    cache.Put("a.png", Stamp(1), nullptr);   // broken
    cache.Get("a.png", Stamp(1), wanted);
    CHECK_FALSE(wanted);
    cache.Get("a.png", Stamp(2), wanted);    // changed on disk
    CHECK(wanted);
}

TEST_CASE("Preview cache: drops the longest unused, never what is on screen") {
    PreviewCache cache(4);
    bool wanted = false;
    const auto show = [&](int i) {
        const std::string name = std::to_string(i);
        cache.Get(name, Stamp(1), wanted);
        if (wanted) cache.Put(name, Stamp(1), nullptr);
    };
    for (int i = 0; i < 20; ++i) { cache.NextFrame(); show(i); }
    CHECK(cache.Size() <= 5);
    cache.Get("19", Stamp(1), wanted);
    CHECK_FALSE(wanted);
    cache.Get("0", Stamp(1), wanted);
    CHECK(wanted);

    // A folder with more files on screen than fit must not make them again and again.
    int made = 0;
    for (int frame = 0; frame < 5; ++frame) {
        cache.NextFrame();
        for (int i = 100; i < 110; ++i) { show(i); made += wanted; }
    }
    CHECK(made == 10);
}
