#pragma once

/**
 * @file InputImporter.hpp
 * @brief Loader back-end for `.ehinput` files (produces an InputActionsAsset).
 */

#include "Asset/Importers/Importer.hpp"
#include "Asset/Input/InputActionsAsset.hpp"

namespace Echelon {

    class InputImporter : public AssetImporter {
    public:
        std::vector<std::string> GetSupportedExtensions() const override { return { ".ehinput" }; }
        AssetType GetAssetType() const override { return AssetType::InputActions; }
        ImportResult Import(const ImportContext& ctx) override {
            auto asset = CreateRef<InputActionsAsset>();
            std::string error;
            if (!ReadInputFile(ctx.GetPath(), asset->Actions, error)) return ImportResult(error);
            return ImportResult(Ref<Asset>(asset));
        }
    };

} // namespace Echelon
