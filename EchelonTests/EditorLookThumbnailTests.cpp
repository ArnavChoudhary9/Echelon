#include <doctest.h>

#include "Echelon/Core/Base.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "ImageThumbnails.hpp"
#include "TempDir.hpp"

#include <filesystem>
#include <future>
#include <string>

namespace {
    // Decoding sets a flag of its thread, so it gets one of its own, as in the editor.
    ThumbnailPixels Decode(const fs::path& file, uint32_t side = kThumbnailSide) {
        return std::async(std::launch::async, [&] { return DecodeThumbnail(file, side); }).get();
    }
}

TEST_CASE("Thumbnails: keep the aspect, the right way up, never larger than the picture") {
    TempDir dir;
    std::string pixels = "P6 400 100 255\n";
    for (int y = 0; y < 100; ++y)
        for (int x = 0; x < 400; ++x) pixels += y < 50 ? std::string("\xFF\x00\x00", 3) : std::string("\x00\x00\xFF", 3);
    dir.Write("wide.ppm", pixels);

    const ThumbnailPixels wide = Decode(dir.Path() / "wide.ppm", 100);
    REQUIRE(wide.Width == 100);
    REQUIRE(wide.Height == 25);
    REQUIRE(wide.Rgba.size() == 100 * 25 * 4);
    CHECK(wide.Rgba[0] == 255);                      // red on top
    CHECK(wide.Rgba[wide.Rgba.size() - 2] == 255);   // blue at the bottom

    dir.Write("dot.ppm", std::string("P6 1 1 255\n\x01\x02\x03", 14));
    const ThumbnailPixels dot = Decode(dir.Path() / "dot.ppm");
    CHECK(dot.Width == 1);
    CHECK(dot.Height == 1);
}

TEST_CASE("Thumbnails: broken, missing and oversized files give nothing") {
    TempDir dir;
    CHECK(Decode(dir.Path() / "missing.png").Width == 0);
    CHECK(Decode(dir.Path()).Width == 0);
    dir.Write("empty.png", "");
    CHECK(Decode(dir.Path() / "empty.png").Width == 0);
    dir.Write("noise.png", "\x89PNG\r\n\x1a\nnot a picture");
    CHECK(Decode(dir.Path() / "noise.png").Width == 0);

    dir.Write("huge.ppm", "P6 30000 30000 255\n");   // refused by its header, before any memory is taken
    CHECK(Decode(dir.Path() / "huge.ppm").Width == 0);

    // Whole files, so only the limit can refuse them. 13, 20 and 20 bytes per pixel, 256 MiB in all.
    const auto flat = [&](const char* name, const std::string& header, size_t bytes) {
        fs::resize_file(dir.Write(name, header), header.size() + bytes);   // sparse
        return Decode(dir.Path() / name).Width;
    };
    CHECK(flat("large.pgm", "P5 4600 4600 255\n", 4600 * 4600) == 0);
    CHECK(flat("fits.pgm", "P5 4000 4000 255\n", 4000 * 4000) == kThumbnailSide);
    CHECK(flat("deep.pgm", "P5 4000 4000 65535\n", 4000 * 4000 * 2) == 0);
    CHECK(flat("light.hdr", "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4000 +X 4000\n", 4000 * 4000 * 4) == 0);
    CHECK(flat("small.hdr", "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 4\n", 64) == 4);
    CHECK(flat("empty.gif", std::string("GIF89a\x40\x1f\x40\x1f\x80\0\0\0\0\0\xff\xff\xff,\0\0\0\0\x40\x1f\x40\x1f\0\2\2D\1\0;", 35), 0) == 0);

    dir.Write("heavy.ppm", "P6 1 1 255\nabc");
    fs::resize_file(dir.Path() / "heavy.ppm", kMaxThumbnailFile + 1);
    CHECK(Decode(dir.Path() / "heavy.ppm").Width == 0);

    CHECK(PreviewStamp::Of(fs::directory_entry(dir.Path())) == PreviewStamp{});   // only regular files are opened
}
