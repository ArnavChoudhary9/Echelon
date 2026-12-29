#include "Asset/Importers/Texture/TextureImporter.hpp"
#include "Asset/Texture/TextureAsset.hpp"
#include "Core/Log.hpp"
#include "Instrumentation/Instrumentation.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <string>

// Image limits: a tiny compressed file can decode to gigabytes.
static constexpr int    kMaxImageSide    = 16384;                  // the usual GPU texture limit
static constexpr size_t kMaxDecodedBytes = size_t(512) << 20;      // e.g. 16384x8192 RGBA8 or 8192x4096 HDR

// stb's working buffers follow the compressed stream, not the image size, so cap those too
// (twice the pixels, for 16-bit PNGs, plus row filter bytes).
static constexpr size_t kMaxStbAllocation = 2 * kMaxDecodedBytes + (size_t(1) << 20);
static void* StbMalloc(size_t size)           { return size <= kMaxStbAllocation ? std::malloc(size) : nullptr; }
static void* StbRealloc(void* p, size_t size) { return size <= kMaxStbAllocation ? std::realloc(p, size) : nullptr; }
#define STBI_MALLOC(size)     StbMalloc(size)
#define STBI_REALLOC(p, size) StbRealloc(p, size)
#define STBI_FREE(p)          std::free(p)

// stb_image: the single translation unit that carries the implementation.
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION   // the editor writes its previews with it
#if defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "stb_image_write.h"
#if defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif

namespace Echelon {

    // ------------------------------------------------------------------
    // sRGB vs linear heuristic
    // ------------------------------------------------------------------
    // Colour textures (albedo/diffuse/emissive) are authored in sRGB and must be
    // decoded through an sRGB format so the GPU linearises them on sample. Data
    // maps (normals, roughness, metallic, AO, height, masks) hold raw values and
    // must stay linear. We cannot tell these apart from the pixels, so we key off
    // common filename conventions and default to sRGB (the common colour case).
    // A future .meta override can make this explicit per-asset.
    static bool LooksLikeLinearData(const std::string& path) {
        // Key off the file NAME only, not the whole path — otherwise a directory
        // component like "platform"/"uniforms"/"normalmaps" trips a substring hint
        // and mis-tags an unrelated colour texture as linear.
        const size_t slash = path.find_last_of("/\\");
        std::string lower = (slash == std::string::npos) ? path : path.substr(slash + 1);
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        static const char* kLinearHints[] = {
            "normal", "_norm", "_nrm", "_n.", "roughness", "_rough", "_r.",
            "metallic", "metalness", "_metal", "_m.", "specular", "_spec",
            "_ao", "occlusion", "height", "_disp", "displacement", "bump",
            "mask", "_data", "_linear", "_orm",
        };
        for (const char* hint : kLinearHints)
            if (lower.find(hint) != std::string::npos)
                return true;
        return false;
    }

    ImportResult TextureImporter::Import(const ImportContext& ctx) {
        ECHELON_PROFILE_FUNCTION();

        const std::string path = ctx.GetPathString();

        // OpenGL samples with the texture origin at the bottom-left, while image
        // files store the top row first. Flip on load so UVs (0,0)=top-left in the
        // authoring tool line up with the mesh texcoords.
        stbi_set_flip_vertically_on_load(1);

        int width = 0, height = 0, channels = 0;
        const bool isHDR = stbi_is_hdr(path.c_str()) != 0;

        // A failure here falls through to the decoder, which reports the reason.
        if (stbi_info(path.c_str(), &width, &height, &channels)) {
            const size_t bytes = static_cast<size_t>(width) * height * 4 * (isHDR ? sizeof(float) : 1);
            if (width > kMaxImageSide || height > kMaxImageSide || bytes > kMaxDecodedBytes)
                return ImportResult("image too large: " + std::to_string(width) + "x" + std::to_string(height) +
                                    " (limits: " + std::to_string(kMaxImageSide) + " per side, " +
                                    std::to_string(kMaxDecodedBytes >> 20) + " MiB decoded)");
        }

        auto texture = CreateRef<TextureAsset>();

        if (isHDR) {
            // HDR is always linear (scene-referred radiance); decode to float RGBA.
            std::unique_ptr<float, decltype(&stbi_image_free)> data(
                stbi_loadf(path.c_str(), &width, &height, &channels, 4), &stbi_image_free);
            if (!data) {
                const char* reason = stbi_failure_reason();
                if (!reason) reason = "unknown";
                ECHELON_LOG_ERROR("[TextureImporter] Failed to load HDR '{}': {}", path, reason);
                return ImportResult(std::string("stb_image (hdr): ") + reason);
            }
            const size_t byteCount = static_cast<size_t>(width) * height * 4 * sizeof(float);
            const auto* bytes = reinterpret_cast<const uint8_t*>(data.get());
            std::vector<uint8_t> pixels(bytes, bytes + byteCount);
            data.reset();

            texture->SetData(std::move(pixels), static_cast<uint32_t>(width),
                             static_cast<uint32_t>(height), TextureFormat::RGBA32_FLOAT,
                             /*generateMips*/ true);

            ECHELON_LOG_INFO("[TextureImporter] Loaded '{}' ({}x{}, {} src channels, HDR/linear RGBA32F).",
                             path, width, height, channels);
            return ImportResult(texture);
        }

        // LDR: force 4 channels (RGBA8) so the GPU format always matches — simplest
        // and avoids row-alignment / format-mismatch pitfalls for odd channel counts.
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(
            stbi_load(path.c_str(), &width, &height, &channels, 4), &stbi_image_free);
        if (!data) {
            const char* reason = stbi_failure_reason();
            if (!reason) reason = "unknown";
            ECHELON_LOG_ERROR("[TextureImporter] Failed to load '{}': {}", path, reason);
            return ImportResult(std::string("stb_image: ") + reason);
        }

        const bool linear = LooksLikeLinearData(path);
        const TextureFormat format = linear ? TextureFormat::RGBA8_UNORM
                                            : TextureFormat::RGBA8_SRGB;

        const size_t byteCount = static_cast<size_t>(width) * height * 4;
        std::vector<uint8_t> pixels(data.get(), data.get() + byteCount);
        data.reset();

        texture->SetData(std::move(pixels), static_cast<uint32_t>(width),
                         static_cast<uint32_t>(height), format, /*generateMips*/ true);

        ECHELON_LOG_INFO("[TextureImporter] Loaded '{}' ({}x{}, {} src channels, {}).",
                         path, width, height, channels, linear ? "linear RGBA8" : "sRGB RGBA8");
        return ImportResult(texture);
    }

} // namespace Echelon
