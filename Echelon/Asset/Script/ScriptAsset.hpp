#pragma once

/**
 * @file ScriptAsset.hpp
 * @brief The source of a `.as` script. It is compiled by whoever runs it, so a broken one still loads
 *        (and is watched).
 */

#include "Asset/Asset.hpp"

#include <string>

namespace Echelon {

    class ScriptAsset : public Asset {
    public:
        std::string Code;

        AssetType GetType() const override { return AssetType::Script; }
        bool IsValid() const override { return true; }
        void ReloadFrom(const Ref<Asset>& fresh) override {
            if (const auto script = std::dynamic_pointer_cast<ScriptAsset>(fresh)) Code = script->Code;
        }
    };

} // namespace Echelon
