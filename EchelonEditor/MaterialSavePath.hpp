#pragma once

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/AssetMetadata.hpp"
#include "Echelon/Project/Project.hpp"

#include <algorithm>

/**
 * @brief The .ehmaterial under the project's Assets folder that holds @p handle, or empty.
 *
 * Save Material writes here rather than to the path typed in the scene, which can be
 * stale after a rename or point outside the project.
 * @param source The component's MaterialSource, tried first.
 */
inline Echelon::fs::path MaterialSavePath(const Echelon::UUID& handle, const std::string& source) {
    using namespace Echelon;
    const auto project = Project::GetActive();
    if (!project || handle.IsNull()) return {};

    std::error_code ec;
    const fs::path assets = fs::canonical(project->GetAssetsDirectory(), ec);
    if (ec) return {};

    // GetHandle also accepts the engine's shader folder, so check the location separately.
    auto matches = [&](const fs::path& file) {
        std::error_code error;
        const fs::path real = fs::canonical(file, error);
        if (error || real.extension() != ".ehmaterial" ||
            std::mismatch(assets.begin(), assets.end(), real.begin(), real.end()).first != assets.end())
            return false;
        return AssetManager::Get().GetHandle(real.string()) == handle;
    };

    const fs::path typed = project->GetAssetsDirectory() / source;
    if (fs::is_regular_file(typed, ec) && matches(typed)) return fs::canonical(typed, ec);

    for (auto it = fs::recursive_directory_iterator(assets, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->path().extension() != ".ehmaterial") continue;
        // Read the .meta first: GetHandle would create one for a file that has none.
        const auto meta = LoadMeta(it->path().string() + ".meta");
        if (meta && meta->Handle == handle && matches(it->path())) return fs::canonical(it->path(), ec);
    }
    return {};
}
