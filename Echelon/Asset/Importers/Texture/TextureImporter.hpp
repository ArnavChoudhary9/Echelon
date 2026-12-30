#pragma once

/**
 * @file TextureImporter.hpp
 * @brief Image loader back-end (produces a TextureAsset) built on stb_image.
 *
 * NOTE: STB_IMAGE_IMPLEMENTATION lives in TextureImporter.cpp (a single TU), not
 * here — defining it in a header would cause multiple-definition link errors. This
 * mirrors the OBJImporter / TINYOBJLOADER_IMPLEMENTATION arrangement.
 */

#include "Core/Base.hpp"
#include "Asset/Importers/Importer.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Echelon {

    class TextureAsset;   // fwd

    class TextureImporter : public AssetImporter {
    public:
        /** @param maxTotalBytes Decoded size of all its loaded textures, over which it refuses more. */
        explicit TextureImporter(size_t maxTotalBytes = DefaultMaxTotalBytes()) : m_MaxTotalBytes(maxTotalBytes) {}

        /** @brief Half of the machine's memory, but at least 4 GiB. */
        static size_t DefaultMaxTotalBytes();

        /** @brief Limit stb_image's buffers on this thread to what an image of this size needs, whatever its file claims. */
        static void LimitDecoder(int width, int height);

        std::vector<std::string> GetSupportedExtensions() const override {
            return { ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".psd", ".gif", ".hdr" };
        }
        AssetType GetAssetType() const override { return AssetType::Texture; }
        ImportResult Import(const ImportContext& ctx) override;

    private:
        size_t m_MaxTotalBytes;
        std::vector<std::pair<std::string, std::weak_ptr<TextureAsset>>> m_Textures;   // by file
    };

} // namespace Echelon
