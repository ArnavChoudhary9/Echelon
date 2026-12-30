#include <doctest.h>

#include "Echelon/Core/Base.hpp"
using namespace Echelon;   // the editor headers expect their includer to do this
#include "Echelon/Asset/Importers/ImportContext.hpp"
#include "Echelon/Asset/Importers/ImportResult.hpp"
#include "Echelon/Asset/Importers/Shader/ShaderImporter.hpp"
#include "MaterialPreviews.hpp"
#include "TempDir.hpp"

#include <chrono>
#include <fstream>
#include <future>
#include <iterator>
#include <string>

namespace {
    // Reading sets a flag of its thread, so it gets one of its own, as in the editor.
    ThumbnailPixels Load(const PreviewFiles& files, const fs::path& source, const std::string& recipe = "r") {
        return std::async(std::launch::async, [&] { return files.Load(source, recipe); }).get();
    }

    ThumbnailPixels Picture(uint32_t side = 4, uint32_t seed = 1) {
        ThumbnailPixels pixels{ side, side, {} };
        for (uint32_t i = 0; i < side * side * 4; ++i) pixels.Rgba.push_back(uint8_t((seed = seed * 1664525 + 1013904223) >> 24));
        return pixels;
    }

    std::string Read(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
    }

    void SetAge(const fs::path& file, int minutes) {
        fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::minutes(minutes));
    }

    size_t CountFiles(const fs::path& folder) {
        return size_t(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
    }
}

TEST_CASE("Preview files: a kept picture comes back until one of its files or the recipe changes") {
    TempDir dir;
    const PreviewFiles files(dir.Path() / "cache/previews");
    const fs::path material = dir.Write("a.ehmaterial", "one"), texture = dir.Write("wood grain.png", "two");
    SetAge(material, 5);
    SetAge(texture, 5);
    CHECK(Load(files, material).Width == 0);

    const ThumbnailPixels made = Picture();
    const auto keep = [&] {
        files.Save(made, material, "r", { PreviewFiles::Stamp(material), PreviewFiles::Stamp(texture) });
        const ThumbnailPixels kept = Load(files, material);
        REQUIRE(kept.Width == 4);
        CHECK(kept.Rgba == made.Rgba);
    };
    keep();
    CHECK(CountFiles(dir.Path() / "cache/previews") == 1);
    CHECK(Load(files, texture).Width == 0);
    CHECK(Load(files, material, "other renderer").Width == 0);

    files.Save(made, material, "r", { PreviewFiles::Stamp(material), PreviewFiles::AssetLine("shader:PBR.slang") });
    std::vector<std::string> assets;
    CHECK(std::async(std::launch::async, [&] { return files.Load(material, "r", &assets); }).get().Width == 4);
    CHECK(assets == std::vector<std::string>{ "shader:PBR.slang" });

    SetAge(material, 4);   // the same text at another time
    CHECK(Load(files, material).Width == 0);
    keep();
    SetAge(texture, 4);
    CHECK(Load(files, material).Width == 0);
    keep();
    const auto time = fs::last_write_time(texture);
    dir.Write("wood grain.png", "longer");   // another size at the same time
    fs::last_write_time(texture, time);
    CHECK(Load(files, material).Width == 0);
    keep();
    fs::remove(texture);
    CHECK(Load(files, material).Width == 0);
}

TEST_CASE("Preview files: a damaged one is no picture, and is replaced") {
    TempDir dir;
    const PreviewFiles files(dir.Path() / "cache");
    const fs::path source = dir.Write("a.png", "x");
    const auto save = [&] { files.Save(Picture(), source, "r", { PreviewFiles::Stamp(source) }); };
    save();
    const fs::path    file = files.FileOf(source);
    const std::string good = Read(file);
    REQUIRE(good.size() > 100);

    for (const size_t size : { size_t(0), size_t(10), good.size() / 2, good.size() - 1 }) {
        dir.Write("cache/" + file.filename().string(), good.substr(0, size));
        CHECK(Load(files, source).Width == 0);
    }
    for (size_t at = 0; at < good.size(); at += 7) {
        std::string bad = good;
        bad[at] = char(bad[at] ^ 0x20);
        dir.Write("cache/" + file.filename().string(), bad);
        CHECK(Load(files, source).Width == 0);
    }
    save();
    CHECK(Load(files, source).Width == 4);

    files.Save(Picture(kThumbnailSide + 1), source, "r", { PreviewFiles::Stamp(source) });   // larger than any preview
    CHECK(Load(files, source).Width == 0);
}

TEST_CASE("Preview files: the oldest go when the folder is full") {
    TempDir dir;
    const fs::path folder = dir.Path() / "cache";
    const PreviewFiles files(folder, 20000);
    for (int i = 0; i < 12; ++i) {
        const fs::path source = dir.Write("s" + std::to_string(i) + ".png", "x");
        files.Save(Picture(32, uint32_t(i + 1)), source, "r", { PreviewFiles::Stamp(source) });   // noise: about 4 KB
        if (fs::exists(files.FileOf(source))) SetAge(files.FileOf(source), 60 - i);
    }
    uintmax_t total = 0;
    for (const auto& entry : fs::directory_iterator(folder)) total += entry.file_size();
    CHECK(total <= 20000);
    CHECK(CountFiles(folder) >= 3);
    CHECK(Load(files, dir.Path() / "s0.png").Width == 0);
    CHECK(Load(files, dir.Path() / "s11.png").Width == 32);
}

TEST_CASE("Preview files: only their own are ever deleted") {
    TempDir dir;
    const fs::path source = dir.Write("a.png", "x"), linked = dir.Write("linked.txt", std::string(5000, 'x'));
    const std::string big(5000, 'x');
    const std::vector<fs::path> keep = {
        dir.Write("real/notes.txt", big), dir.Write("real/photo.png", big), dir.Write("real/0123456789abcdef.txt", big),
        dir.Write("real/0123456789ABCDEF.png", big), dir.Write("real/0123456789abcdef.png/inside.png", big),
    };
    const fs::path stale = dir.Write("real/1123456789abcdef.png", big), cut = dir.Write("real/2123456789abcdef.png.ehtmp", big);
    for (const fs::path& file : keep) SetAge(file, 60);
    SetAge(stale, 60);
    SetAge(cut, 60);
    fs::create_symlink(linked, dir.Path() / "real/3123456789abcdef.png");
    fs::create_directory_symlink(dir.Path() / "real", dir.Path() / "previews");

    PreviewFiles(dir.Path() / "previews", 1000).Save(Picture(), source, "r", { PreviewFiles::Stamp(source) });
    for (const fs::path& file : keep) CHECK(fs::exists(file));
    CHECK(fs::is_symlink(dir.Path() / "real/3123456789abcdef.png"));
    CHECK(fs::exists(linked));
    CHECK_FALSE(fs::exists(stale));
    CHECK_FALSE(fs::exists(cut));
}

TEST_CASE("Preview files: without a usable folder nothing is kept and nothing breaks") {
    TempDir dir;
    const fs::path source = dir.Write("a.png", "x");
    for (const PreviewFiles& files : { PreviewFiles({}), PreviewFiles(source / "below a file") }) {
        files.Save(Picture(), source, "r", { PreviewFiles::Stamp(source) });
        CHECK(Load(files, source).Width == 0);
    }
    const PreviewFiles files(dir.Path() / "cache");
    files.Save(Picture(), source, "r", { PreviewFiles::Stamp(dir.Path() / "missing") });
    CHECK_FALSE(fs::exists(dir.Path() / "cache"));
}

TEST_CASE("Preview files: an image is decoded once") {
    TempDir dir;
    const PreviewFiles files(dir.Path() / "cache");
    const fs::path image = dir.Write("dot.ppm", std::string("P6 1 1 255\n\x01\x02\x03", 14));
    const auto get = [&] { return std::async(std::launch::async, [&] { return LoadOrDecodeThumbnail(image, files); }).get(); };
    CHECK(get().Width == 1);
    const auto time = fs::last_write_time(image);
    dir.Write("dot.ppm", std::string("P6 1 1 255\n\x09\x09\x09", 14));
    fs::last_write_time(image, time);   // nothing to notice: the kept one must be used
    CHECK(get().Rgba[0] == 1);
    SetAge(image, 1);
    CHECK(get().Rgba[0] == 9);
}

TEST_CASE("Material previews: the recipe follows the renderer, its files and the pipeline, not the folder") {
    TempDir dir;
    PreviewSetup setup{ "Ray", dir.Path() / "Ray", dir.Path() / "Forward.ehpipeline" };
    const fs::path shader = dir.Write("Ray/Shaders/PBR.slang", "a");
    dir.Write("Ray/Renderer.so", "b");
    SetAge(shader, 5);

    std::string last = setup.Recipe();
    CHECK(setup.Recipe() == last);
    const auto changed = [&] { const std::string old = std::exchange(last, setup.Recipe()); return old != last; };
    fs::rename(dir.Path() / "Ray", dir.Path() / "Mounted");
    setup.RendererFolder = dir.Path() / "Mounted";
    CHECK_FALSE(changed());
    SetAge(dir.Path() / "Mounted/Shaders/PBR.slang", 4);
    CHECK(changed());
    dir.Write("Mounted/Shaders/PBR.slang.meta", "");   // written by the engine, says nothing about the picture
    CHECK_FALSE(changed());
    dir.Write("Mounted/Shaders/New.slang", "");
    CHECK(changed());
    dir.Write("Forward.ehpipeline", "Passes: []");
    CHECK(changed());
    setup.RendererName = "Toon";
    CHECK(changed());
}

TEST_CASE("Material previews: files that changed in this run or are missing keep a preview off the disk") {
    TempDir dir;
    const fs::path old = dir.Write("old.png", "x"), own = dir.Write("Ray/PBR.slang", "x");
    SetAge(old, 60);
    SetAge(own, 60);
    PreviewSources sources(dir.Path() / "Ray");
    sources.Add(old);
    sources.Add(own);
    CHECK(sources.Complete);
    CHECK(sources.Stamps.size() == 1);   // the renderer's own are in the recipe
    sources.AddAsset(dir.Write("Ray/Shaders/PBR.slang", "x"));
    CHECK(sources.Stamps.back() == "+ shader:PBR.slang\n");
    sources.Add(dir.Path() / "missing.png");
    CHECK_FALSE(sources.Complete);

    PreviewSources fresh(dir.Path() / "Ray");
    fresh.Add(dir.Write("new.png", "x"));
    CHECK_FALSE(fresh.Complete);
}

TEST_CASE("Material previews: a shader names every file it was compiled from") {
    TempDir dir;
    dir.Write("Common.slang", "module Common; public float Half() { return 0.5; }");
    const auto shader = ShaderImporter().Import(ImportContext(dir.Write("Main.slang",
        "import Common; RWStructuredBuffer<float> u_Out;\n"
        "[shader(\"compute\")] [numthreads(1,1,1)] void computeMain() { u_Out[0] = Half(); }"))).GetAs<ShaderAsset>();
    REQUIRE(shader);
    const auto names = [&](const char* name) {
        return std::any_of(shader->SourceFiles.begin(), shader->SourceFiles.end(), [&](const std::string& file) {
            std::error_code ec;
            return fs::equivalent(file, dir.Path() / name, ec);
        });
    };
    CHECK(names("Main.slang"));
    CHECK(names("Common.slang"));
}
