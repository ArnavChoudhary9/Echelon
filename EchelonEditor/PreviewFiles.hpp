#pragma once

/**
 * @file PreviewFiles.hpp
 * @brief The Content Browser's previews as PNG files in the user's cache folder, so each is made only once.
 *
 * One file per source, named by a hash of its path. Behind the PNG's own data (viewers ignore it)
 * stands what the picture was made from: a recipe, then size and time of every file involved, then
 * a checksum. Anything that doesn't match means the preview must be made again.
 */

#include "Echelon/Asset/Importers/Texture/TextureImporter.hpp"
#include "Echelon/Core/Base.hpp"
#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Core/Log.hpp"

#include "stb_image.h"
#include "stb_image_write.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct ThumbnailPixels {
    uint32_t             Width = 0, Height = 0;   ///< 0: there is no picture
    std::vector<uint8_t> Rgba;                    ///< rows as they were given: images top first, spheres bottom first
};

inline constexpr uint32_t kThumbnailSide = 160;   // about 1.5x the size it is shown at

class PreviewFiles {
public:
    /** @param folder  created on the first Save(); empty: nothing is kept */
    explicit PreviewFiles(fs::path folder, uintmax_t maxBytes = uintmax_t(64) << 20)
        : m_Folder(std::move(folder)), m_MaxBytes(maxBytes) {}

    /** @brief Path, size and time of a file as one line; empty if it is not a regular file. */
    static std::string Stamp(const fs::path& file) {
        std::error_code ec;
        const fs::path path = fs::absolute(file, ec).lexically_normal();
        if (!fs::is_regular_file(path, ec)) return {};
        const auto size = fs::file_size(path, ec);
        const auto time = fs::last_write_time(path, ec);
        if (ec) return {};
        return std::to_string(size) + ' ' + std::to_string(time.time_since_epoch().count()) + ' ' + path.string() + '\n';
    }

    static uint64_t Hash(std::string_view text) {   // FNV-1a: std::hash may differ between builds
        uint64_t hash = 14695981039346656037ull;
        for (const char c : text) hash = (hash ^ static_cast<uint8_t>(c)) * 1099511628211ull;
        return hash;
    }

    /** @brief An asset the picture shows, as AssetManager::GetHandle() finds it again; not checked by Load(). */
    static std::string AssetLine(const std::string& source) { return "+ " + source + '\n'; }

    /** @brief The kept preview of a file, or nothing if it is missing, damaged or out of date.
     *         Worker threads only, like DecodeThumbnail().
     *  @param assets  receives what was given to Save() as AssetLine() */
    ThumbnailPixels Load(const fs::path& source, const std::string& recipe, std::vector<std::string>* assets = nullptr) const try {
        if (m_Folder.empty()) return {};
        std::error_code ec;
        const fs::path file = FileOf(source);
        if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > kMaxFile) return {};
        std::ifstream in(file, std::ios::binary);
        const std::string data{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };

        if (data.size() < kFooter) return {};
        const std::string_view body(data.data(), data.size() - kFooter);
        const std::string footer = data.substr(body.size());
        const size_t infoSize = std::strtoull(footer.substr(16, 8).c_str(), nullptr, 16);
        if (infoSize > body.size() || Footer(body, infoSize) != footer) return {};

        const std::string_view png = body.substr(0, body.size() - infoSize);
        std::string_view info = body.substr(png.size());
        const std::string start = Head(recipe) + Stamp(source);   // the source is always the first file
        if (!info.starts_with(start)) return {};
        info.remove_prefix(start.size());
        while (!info.empty()) {
            const std::string line(info.substr(0, info.find('\n') + 1));
            if (line.starts_with("+ ")) {
                if (assets) assets->push_back(line.substr(2, line.size() - 3));
                info.remove_prefix(line.size());
                continue;
            }
            const size_t path = line.find(' ', line.find(' ') + 1);
            if (line.empty() || path == std::string::npos) return {};
            if (Stamp(line.substr(path + 1, line.size() - path - 2)) != line) return {};
            info.remove_prefix(line.size());
        }

        int w = 0, h = 0, channels = 0;
        const auto* bytes = reinterpret_cast<const stbi_uc*>(png.data());
        if (!stbi_info_from_memory(bytes, static_cast<int>(png.size()), &w, &h, &channels)
            || w > int(kThumbnailSide) || h > int(kThumbnailSide)) return {};   // not made by Save()
        Echelon::TextureImporter::LimitDecoder(w, h);
        stbi_set_flip_vertically_on_load_thread(0);
        const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
            stbi_load_from_memory(bytes, static_cast<int>(png.size()), &w, &h, &channels, 4), &stbi_image_free);
        if (!pixels || w <= 0 || h <= 0) return {};
        return { uint32_t(w), uint32_t(h), { pixels.get(), pixels.get() + size_t(w) * h * 4 } };
    } catch (const std::exception&) {
        return {};
    }

    /**
     * @brief Keep a preview, then delete the oldest ones if there are too many. A failure only
     *        means that it is made again next time.
     * @param stamps  Stamp() of the source and then of the other files, taken before they were read, and AssetLine()s
     */
    void Save(const ThumbnailPixels& pixels, const fs::path& source, const std::string& recipe,
              const std::vector<std::string>& stamps) const try {
        if (m_Folder.empty() || pixels.Width == 0) return;
        std::string data;
        stbi_write_png_to_func([](void* out, void* bytes, int size) {
            static_cast<std::string*>(out)->append(static_cast<const char*>(bytes), size_t(size));
        }, &data, int(pixels.Width), int(pixels.Height), 4, pixels.Rgba.data(), int(pixels.Width) * 4);

        const size_t png = data.size();
        data += Head(recipe);
        for (const std::string& stamp : stamps) {
            if (std::count(stamp.begin(), stamp.end(), '\n') != 1) return;   // gone, or a line break in its name
            data += stamp;
        }
        data += Footer(data, data.size() - png);

        std::error_code ec;
        fs::create_directories(m_Folder, ec);
        if (!Echelon::WriteFileAtomic(FileOf(source), data)) {
            static std::atomic_flag s_Logged;
            if (!s_Logged.test_and_set())
                ECHELON_LOG_WARN("[Preview] Can't write to '{}'; previews are made again on the next start.", m_Folder.string());
            return;
        }
        DeleteOldest();
    } catch (const std::exception&) {   // e.g. out of memory
    }

    fs::path FileOf(const fs::path& source) const {
        std::error_code ec;
        char name[32];
        std::snprintf(name, sizeof(name), "%016llx.png",
                      static_cast<unsigned long long>(Hash(fs::absolute(source, ec).lexically_normal().string())));
        return m_Folder / name;
    }

private:
    static constexpr size_t    kFooter  = 24;                    // checksum and length of the text, in hex
    static constexpr uintmax_t kMaxFile = uintmax_t(4) << 20;    // far more than a preview needs

    // Raise the number when previews are drawn or stored differently.
    static std::string Head(const std::string& recipe) { return "\nEchelon preview 1 " + recipe + '\n'; }

    static std::string Footer(std::string_view body, size_t infoSize) {
        char text[kFooter + 1];
        std::snprintf(text, sizeof(text), "%016llx%08x", static_cast<unsigned long long>(Hash(body)),
                      static_cast<unsigned>(infoSize));
        return text;
    }

    // The folder may hold the user's files, or be a link to a folder that does.
    static bool IsOurs(std::string_view name) {
        if (name.ends_with(Echelon::kTempFileExtension))   // of a save that was cut off
            name.remove_suffix(std::string_view(Echelon::kTempFileExtension).size());
        return name.size() == 20 && name.ends_with(".png")
            && name.substr(0, 16).find_first_not_of("0123456789abcdef") == std::string_view::npos;
    }

    void DeleteOldest() const {
        struct Kept { fs::file_time_type Time; uintmax_t Size; fs::path File; };
        std::vector<Kept> files;
        uintmax_t total = 0;
        std::error_code ec;
        for (fs::directory_iterator it(m_Folder, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code gone;   // another editor may be deleting too
            if (!IsOurs(it->path().filename().string()) || !fs::is_regular_file(it->symlink_status(gone))) continue;
            Kept kept{ it->last_write_time(gone), it->file_size(gone), it->path() };
            if (gone) continue;
            total += kept.Size;
            files.push_back(std::move(kept));
        }
        if (total <= m_MaxBytes) return;
        std::sort(files.begin(), files.end(), [](const Kept& a, const Kept& b) { return a.Time < b.Time; });
        for (const Kept& kept : files) {
            if (total <= m_MaxBytes) break;
            if (fs::remove(kept.File, ec)) total -= kept.Size;
        }
    }

    fs::path  m_Folder;
    uintmax_t m_MaxBytes;
};
