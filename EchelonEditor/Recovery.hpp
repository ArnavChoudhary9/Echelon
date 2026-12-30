#pragma once

/**
 * @file Recovery.hpp
 * @brief Copies of unsaved work, written to the state folder when the editor crashes.
 *        Nothing here writes into the project; restoring only changes what is in memory.
 */

#include "MaterialEdits.hpp"

#include "Echelon/Core/UUID.hpp"
#include "Echelon/Core/Version.hpp"
#include "Echelon/Scene/SceneSerializer.hpp"

#include "yaml-cpp/yaml.h"

#include <fstream>
#include <iterator>

namespace Recovery {

    using Echelon::fs::path;
    inline constexpr const char* kManifest = "recovery.yaml";

    /** @brief Where the project's recovery folders are, under @p stateDir; empty if there is no state folder. */
    inline path Folder(const path& stateDir, const path& projectRoot) {
        if (stateDir.empty()) return {};
        std::error_code ec;
        const path root = Echelon::fs::weakly_canonical(projectRoot, ec);
        return stateDir / "Recovery" / Echelon::UUID::FromName((ec ? projectRoot : root).string()).ToString();
    }

    /** @brief This editor's own folder, so that no other editor writes to or removes it. */
    inline path New(const path& base) { return base.empty() ? path{} : base / Echelon::UUID().ToString(); }

    /** @brief The newest recovery under @p base, or empty. A damaged one counts: restoring it says so. */
    inline path Find(const path& base) {
        std::error_code ec;
        path newest;
        Echelon::fs::file_time_type time{};
        for (auto it = Echelon::fs::directory_iterator(base, ec); !ec && it != Echelon::fs::directory_iterator(); it.increment(ec)) {
            std::error_code error;
            // A dot marks an unfinished copy (.tmp) or one set aside (.kept).
            if (!it->is_directory(error) || it->path().filename().string().find('.') != std::string::npos) continue;
            const auto written = it->last_write_time(error);
            if (newest.empty() || written > time) { newest = it->path(); time = written; }
        }
        return newest;
    }

    /** @brief Rename a recovery that could not be restored, so it is kept but not offered again. */
    inline path SetAside(const path& folder) {
        const path aside = folder.string() + ".kept";
        std::error_code ec;
        Echelon::fs::rename(folder, aside, ec);
        return ec ? folder : aside;
    }

    /** @brief A crash on request, for testing recovery: creating the named file. Debug builds only. */
    inline bool TestCrashRequested() {
#ifdef ECHELON_DEBUG
        std::error_code ec;
        const char* trigger = std::getenv("ECHELON_TEST_CRASH_FILE");
        return trigger && Echelon::fs::remove(trigger, ec);
#else
        return false;
#endif
    }

    inline void Discard(const path& folder) {
        std::error_code ec;
        if (!folder.empty()) Echelon::fs::remove_all(folder, ec);
    }

    inline std::string Read(const path& file) {
        std::ifstream in(file, std::ios::binary);
        return { std::istreambuf_iterator<char>(in), {} };
    }

    /** @brief A serialized scene without the handles that loading fills in from the sources. */
    inline std::string Comparable(const path& file) {
        YAML::Node root = YAML::LoadFile(file.string());
        for (YAML::Node entity : root["Entities"])
            for (const std::string kind : { "Mesh", "Material" })
                if (YAML::Node component = entity[kind + "Component"])
                    if (!component[kind + "Source"].as<std::string>("").empty()) component.remove(kind + "Handle");
        return YAML::Dump(root);
    }

    /**
     * @brief Write copies of what differs from the files into @p folder. False if nothing was written.
     * @param replaces An older recovery that was restored: removed once everything is in the new one.
     */
    inline bool Write(const path& folder, Echelon::Project& project, const MaterialEdits& materials,
                      const path& replaces = {}) {
        using namespace Echelon;
        if (folder.empty()) return false;
        std::error_code ec;
        const path temp = folder.string() + kTempFileExtension;
        fs::remove_all(temp, ec);
        fs::create_directories(temp);

        YAML::Node manifest;
        manifest["Version"] = kFileVersion;
        bool complete = true;
        const path scenePath = project.GetCurrentScenePath();
        if (const auto scene = project.GetCurrentScene()) {
            const path copy = temp / "scene.ehscene";
            if (!SceneSerializer(scene).Serialize(copy)) complete = false;
            else {
                // Unchanged means: the same as the file would be if it were loaded and saved again.
                const auto disk = CreateRef<Scene>();
                const path compare = temp / "disk.ehscene";
                // No file and nothing in the scene: a new one that was never touched.
                const bool unchanged = !fs::exists(scenePath, ec)
                    ? YAML::LoadFile(copy.string())["Entities"].size() == 0
                    : fs::is_regular_file(scenePath, ec) && SceneSerializer(disk).Deserialize(scenePath) &&
                      SceneSerializer(disk).Serialize(compare) && Comparable(compare) == Comparable(copy);
                fs::remove(compare, ec);
                if (unchanged) fs::remove(copy, ec);
                else manifest["Scene"] = scenePath.string();
            }
        }

        int n = 0;
        for (const auto& e : materials.All()) {
            if (!e.Kept()->Unsaved) continue;
            path target = MaterialSavePath(e.Handle, e.Source);
            const bool missing = target.empty();   // deleted or moved: the edits are still kept
            if (missing) target = project.GetAssetsDirectory() / e.Source;
            const std::string file = "material" + std::to_string(n++) + ".ehmaterial";
            if (!SaveMaterial(e.Kept(), temp / file)) {
                complete = false;
                continue;
            }
            YAML::Node item;
            item["File"] = file;
            item["Target"] = target.string();
            if (missing) item["Missing"] = true;
            manifest["Materials"].push_back(item);
        }

        YAML::Emitter out;
        out << manifest;
        const bool any = manifest["Scene"] || manifest["Materials"];
        if (!any || !WriteFileAtomic(temp / kManifest, out.c_str())) {
            if (!any) fs::remove_all(temp, ec);
            return false;
        }
        fs::rename(temp, folder, ec);
        if (ec) return false;
        if (complete) Discard(replaces);
        return true;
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
            if (!manifest["Scene"] && !manifest["Materials"]) return " (the list of copies is empty or damaged)";
            // Failing keeps the folder: a newer editor may have stored more than is restored here.
            if (WarnIfNewer(manifest, folder / kManifest)) failed += " (parts made by a newer version of Echelon)";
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
                if (item["Missing"].as<bool>(false) || !live || !copy || !copy->IsValid() ||
                    !live->IsForSelectedRenderer() || !copy->IsForSelectedRenderer()) {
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
