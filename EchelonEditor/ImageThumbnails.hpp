#pragma once

/**
 * @file ImageThumbnails.hpp
 * @brief Small pictures of image files for the Content Browser.
 *
 * Read straight from the file, never through the AssetManager: that would upload the full-size
 * texture and create a .meta file only because somebody looked into a folder. One image at a time
 * is decoded on a worker thread, and only images that are on screen are asked for. The result is
 * kept as a file (PreviewFiles), so an unchanged image is decoded once, not on every start.
 */

#include "PreviewCache.hpp"
#include "PreviewFiles.hpp"

#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Platform/OS.hpp"

#include "stb_image.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <future>
#include <memory>
#include <vector>

inline constexpr uintmax_t kMaxThumbnailFile   = uintmax_t(64) << 20;
inline constexpr int64_t   kMaxThumbnailDecode = int64_t(256) << 20;   // memory stb_image takes for it, about

/** @brief Decode an image and shrink it to fit maxSide, keeping its aspect. Worker threads only: it
 *         sets stb's per-thread flip flag and buffer limit, which the texture importer's thread must keep. */
inline ThumbnailPixels DecodeThumbnail(const fs::path& file, uint32_t maxSide = kThumbnailSide) try {
    std::error_code ec;
    const std::string name = file.string();
    if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > kMaxThumbnailFile) return {};

    int w = 0, h = 0, channels = 0;
    Echelon::TextureImporter::LimitDecoder(0, 0);
    if (!stbi_info(name.c_str(), &w, &h, &channels) || w <= 0 || h <= 0) return {};
    // Per pixel at the worst: a progressive JPEG's coefficients, planes and result; 16-bit or float buffers and the result.
    const int64_t perPixel = stbi_is_hdr(name.c_str()) || stbi_is_16_bit(name.c_str()) ? 20 : 13;
    if (int64_t(w) * h > kMaxThumbnailDecode / perPixel) return {};
    Echelon::TextureImporter::LimitDecoder(w, h);

    stbi_set_flip_vertically_on_load_thread(0);
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> source(
        stbi_load(name.c_str(), &w, &h, &channels, 4), &stbi_image_free);
    if (!source) return {};

    ThumbnailPixels out;
    const double scale = std::min(1.0, double(maxSide) / std::max(w, h));
    out.Width  = std::max(1u, static_cast<uint32_t>(w * scale + 0.5));
    out.Height = std::max(1u, static_cast<uint32_t>(h * scale + 0.5));
    out.Rgba.resize(size_t(out.Width) * out.Height * 4);

    // Average of the source pixels under each target pixel. Colours count by their alpha, or the
    // hidden colour of transparent pixels would show as a fringe.
    for (uint32_t y = 0; y < out.Height; ++y) {
        const size_t y0 = size_t(y) * h / out.Height, y1 = std::max(y0 + 1, size_t(y + 1) * h / out.Height);
        for (uint32_t x = 0; x < out.Width; ++x) {
            const size_t x0 = size_t(x) * w / out.Width, x1 = std::max(x0 + 1, size_t(x + 1) * w / out.Width);
            uint64_t sum[4] = {};
            for (size_t sy = y0; sy < y1; ++sy)
                for (size_t sx = x0; sx < x1; ++sx) {
                    const stbi_uc* p = source.get() + (sy * w + sx) * 4;
                    for (int c = 0; c < 3; ++c) sum[c] += uint64_t(p[c]) * p[3];
                    sum[3] += p[3];
                }
            uint8_t* target = &out.Rgba[(size_t(y) * out.Width + x) * 4];
            for (int c = 0; c < 3; ++c) target[c] = static_cast<uint8_t>(sum[3] ? sum[c] / sum[3] : 0);
            target[3] = static_cast<uint8_t>(sum[3] / ((y1 - y0) * (x1 - x0)));
        }
    }
    return out;
} catch (const std::exception&) {   // e.g. out of memory
    return {};
}

/** @brief The kept thumbnail of an image, or a new one, which is then kept. Worker threads only. */
inline ThumbnailPixels LoadOrDecodeThumbnail(const fs::path& file, const PreviewFiles& files) {
    ThumbnailPixels pixels = files.Load(file, "image");
    if (pixels.Width) {
        ECHELON_LOG_DEBUG("[Preview] Loaded from the cache: '{}'", file.string());
        return pixels;
    }
    const std::string stamp = PreviewFiles::Stamp(file);   // before reading: a later change must not go unnoticed
    pixels = DecodeThumbnail(file);
    if (pixels.Width) ECHELON_LOG_DEBUG("[Preview] Decoded: '{}'", file.string());
    files.Save(pixels, file, "image", { stamp });
    return pixels;
}

/** @brief Upload a preview; null without a picture or a device. */
inline Echelon::Ref<Echelon::Texture> UploadPreview(const ThumbnailPixels& pixels) {
    const auto device = Echelon::GraphicsAPI::GetDevice();
    if (!device || pixels.Width == 0) return nullptr;
    Echelon::TextureDesc desc;
    desc.Width     = pixels.Width;
    desc.Height    = pixels.Height;
    desc.Format    = Echelon::TextureFormat::RGBA8_UNORM;
    desc.Usage     = Echelon::TextureUsage::Sampled;
    desc.DebugName = "Preview";
    auto texture = device->CreateTexture(desc);
    if (texture) texture->SetData(pixels.Rgba.data(), pixels.Rgba.size());
    return texture;
}

/** @brief Where previews are kept between runs. */
inline PreviewFiles UserPreviewFiles() {
    const fs::path cache = Echelon::OS::GetUserCacheDir();
    return PreviewFiles(cache.empty() ? cache : cache / "previews");
}

class ImageThumbnails {
public:
    /** @brief Collect the finished picture, if any. Call once per frame. */
    void Update() {
        m_Cache.NextFrame();
        if (!m_Job.valid() || m_Job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const ThumbnailPixels pixels = m_Job.get();
        m_Cache.Put(m_JobFile, m_JobStamp, UploadPreview(pixels));
    }

    /** @brief The thumbnail of a file that is on screen; null while it is made and when it can't be. */
    Echelon::Ref<Echelon::Texture> Get(const fs::path& file, const PreviewStamp& stamp) {
        bool wanted = false;
        auto picture = m_Cache.Get(file, stamp, wanted);
        if (wanted && !m_Job.valid()) {   // busy: it is asked for again next frame
            m_JobFile  = file;
            m_JobStamp = stamp;
            m_Job = std::async(std::launch::async, [file, files = m_Files] { return LoadOrDecodeThumbnail(file, files); });
        }
        return picture;
    }

private:
    PreviewFiles                 m_Files = UserPreviewFiles();
    PreviewCache                 m_Cache{ 256 };   // up to 100 KiB each
    std::future<ThumbnailPixels> m_Job;            // the one being decoded
    fs::path                     m_JobFile;
    PreviewStamp                    m_JobStamp;
};
