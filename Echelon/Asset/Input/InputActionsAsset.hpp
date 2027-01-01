#pragma once

/**
 * @file InputActionsAsset.hpp
 * @brief The actions of a `.ehinput` file.
 */

#include "Asset/Asset.hpp"
#include "Echelon/Platform/InputActions.hpp"

namespace Echelon {

    class InputActionsAsset : public Asset {
    public:
        std::vector<InputAction> Actions;

        AssetType GetType() const override { return AssetType::InputActions; }
        bool IsValid() const override { return true; }
        void ReloadFrom(const Ref<Asset>& fresh) override {
            if (const auto input = std::dynamic_pointer_cast<InputActionsAsset>(fresh)) Actions = input->Actions;
        }
    };

} // namespace Echelon
