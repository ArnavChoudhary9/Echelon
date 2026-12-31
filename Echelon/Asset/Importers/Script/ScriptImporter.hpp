#pragma once

/**
 * @file ScriptImporter.hpp
 * @brief Loader back-end for `.as` files (produces a ScriptAsset).
 */

#include "Asset/Importers/Importer.hpp"
#include "Asset/Script/ScriptAsset.hpp"

#include <fstream>
#include <iterator>

namespace Echelon {

    class ScriptImporter : public AssetImporter {
    public:
        std::vector<std::string> GetSupportedExtensions() const override { return { ".as" }; }
        AssetType GetAssetType() const override { return AssetType::Script; }
        ImportResult Import(const ImportContext& ctx) override {
            std::ifstream in(ctx.GetPath(), std::ios::binary);
            if (!in) return ImportResult("Could not read the file");
            auto script = CreateRef<ScriptAsset>();
            script->Code.assign(std::istreambuf_iterator<char>(in), {});
            return ImportResult(Ref<Asset>(script));
        }
    };

} // namespace Echelon
