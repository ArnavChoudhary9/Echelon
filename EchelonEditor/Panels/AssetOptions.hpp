#pragma once

/**
 * @file AssetOptions.hpp
 * @brief The project's assets that the Inspector's pickers offer.
 */

#include "Echelon/Application/Application.hpp"
#include "Echelon/Project/Project.hpp"

#include <filesystem>
#include <string>
#include <vector>

struct AssetOptions {
    std::vector<std::string> Meshes, Materials, Scripts;

    void Refresh() {
        Meshes     = { "Sphere", "Cube", "Plane" };
        Materials.clear();
        Scripts.clear();

        auto project = Application::Get().GetProject();
        if (!project) return;

        const std::filesystem::path root      = project->GetRootDirectory();
        const std::filesystem::path assetsDir = root / "Assets";
        const std::filesystem::path base      = std::filesystem::is_directory(assetsDir) ? assetsDir : root;
        try {
            for (const auto& e : std::filesystem::recursive_directory_iterator(
                     root, std::filesystem::directory_options::skip_permission_denied)) {
                if (!e.is_regular_file()) continue;
                const std::string ext = e.path().extension().string();
                try {
                    const std::filesystem::path rel = std::filesystem::relative(e.path(), base);
                    if (rel.begin() != rel.end() && rel.begin()->string() == "..") continue;
                    const std::string relStr = rel.string();
                    if (ext == ".obj")
                        Meshes.push_back(relStr);
                    else if (ext == ".ehmaterial")
                        Materials.push_back(relStr);
                    else if (ext == ".as")
                        Scripts.push_back(relStr);
                } catch (...) {}
            }
        } catch (...) {}
    }
};
