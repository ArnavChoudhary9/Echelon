#pragma once

/**
 * @file Recovery.hpp
 * @brief Copies of unsaved work, written to the state folder when the editor crashes.
 *        Nothing here writes into the project; restoring only changes what is in memory.
 */

#include "MaterialEdits.hpp"

#include "Echelon/Core/UUID.hpp"
#include "Echelon/Scene/SceneSerializer.hpp"

#include "yaml-cpp/yaml.h"

#include <fstream>
#include <iterator>

namespace Recovery {

    using Echelon::fs::path;
    inline constexpr const char* kManifest = "recovery.yaml";

    /** @brief The project's recovery folder under @p stateDir; empty if there is no state folder. */
    inline path Folder(const path& stateDir, const path& projectRoot) {
        if (stateDir.empty()) return {};
        std::error_code ec;
        const path root = Echelon::fs::weakly_canonical(projectRoot, ec);
        return stateDir / "Recovery" / Echelon::UUID::FromName((ec ? projectRoot : root).string()).ToString();
    }

    inline bool Exists(const path& folder) {
        std::error_code ec;
        return !folder.empty() && Echelon::fs::is_regular_file(folder / kManifest, ec);
    }

    inline void Discard(const path& folder) {
        std::error_code ec;
        if (!folder.empty()) Echelon::fs::remove_all(folder, ec);
    }

    inline std::string Read(const path& file) {
        std::ifstream in(file, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }

    /** @brief Replace @p folder with copies of what differs from the files. False if nothing was written. */
    inline bool Write(const path& folder, Echelon::Project& project, const MaterialEdits& materials) {
        using namespace Echelon;
        if (folder.empty()) return false;
        std::error_code ec;
        const path temp = folder.string() + kTempFileExtension;   // the older copy stays until this one is whole
        fs::remove_all(temp, ec);
        fs::create_directories(temp);

        YAML::Node manifest;
        bool complete = true;
        const path scenePath = project.GetCurrentScenePath();
        if (const auto scene = project.GetCurrentScene()) {
            const path copy = temp / "scene.ehscene";
            if (!SceneSerializer(scene).Serialize(copy)) complete = false;
            else {
                // Unchanged means: the same as the file would be if it were loaded and saved again.
                const auto disk = CreateRef<Scene>();
                const path compare = temp / "disk.ehscene";
                const bool unchanged = fs::is_regular_file(scenePath, ec) && SceneSerializer(disk).Deserialize(scenePath) &&
                                       SceneSerializer(disk).Serialize(compare) && Read(compare) == Read(copy);
                fs::remove(compare, ec);
                if (unchanged) fs::remove(copy, ec);
                else manifest["Scene"] = scenePath.string();
            }
        }

        int n = 0;
        for (const auto& e : materials.All()) {
            if (!e.Kept()->Unsaved) continue;
            const path target = MaterialSavePath(e.Handle, e.Source);
            const std::string file = "material" + std::to_string(n++) + ".ehmaterial";
            if (target.empty() || !SaveMaterial(e.Kept(), temp / file)) {
                complete = false;
                continue;
            }
            YAML::Node item;
            item["File"] = file;
            item["Target"] = target.string();
            manifest["Materials"].push_back(item);
        }

        // An incomplete set must not replace an older one, which may be the only copy of what is missing.
        if (!complete && Exists(folder)) return false;

        YAML::Emitter out;
        out << manifest;
        const bool any = manifest["Scene"] || manifest["Materials"];
        if (any && !WriteFileAtomic(temp / kManifest, out.c_str())) return false;
        fs::remove_all(folder, ec);
        if (any) fs::rename(temp, folder, ec);
        else fs::remove_all(temp, ec);
        return any && !ec;
    }

    /**
     * @brief Put the copies back into memory, as unsaved changes.
     * @param scene Set to the restored scene, if there was one.
     * @return What could not be restored; empty on full success.
     */
    inline std::string Restore(const path& folder, Echelon::Project& project, MaterialEdits& materials,
                               Echelon::Ref<Echelon::Scene>& scene) {
        using namespace Echelon;
        std::string failed;
        try {
            const YAML::Node manifest = YAML::LoadFile((folder / kManifest).string());
            if (const YAML::Node target = manifest["Scene"]) {
                scene = project.RestoreScene(folder / "scene.ehscene", target.as<std::string>());
                if (!scene) failed += " " + target.as<std::string>();
            }
            for (const YAML::Node& item : manifest["Materials"]) {
                const std::string target = item["Target"].as<std::string>();
                const path file = folder / path(item["File"].as<std::string>()).filename();
                auto& assets = AssetManager::Get();
                const UUID handle = assets.GetHandle(target);
                const auto live = assets.GetAssetAs<Material>(handle);
                const auto copy = MaterialImporter().Import(ImportContext(file)).GetAs<Material>();
                if (!live || !copy || !live->IsForSelectedRenderer() || !copy->IsForSelectedRenderer()) {
                    failed += " " + target;
                    continue;
                }
                copy->OnDisk.reset();   // so the first save backs the original up
                live->ReloadFrom(copy);
                materials.Edited(live, handle, target);
            }
        } catch (const std::exception& e) {
            failed += std::string(" ") + e.what();
        }
        return failed;
    }
}
