#pragma once

/**
 * @file RecentProjects.hpp
 * @brief Most-recently-opened projects, persisted per user in
 *        <OS::GetUserConfigDir()>/recent.yaml (~/.config/Echelon/recent.yaml on Linux).
 */

#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/Platform/OS.hpp"
#include "Echelon/Renderer/RendererLoader.hpp"   // ExecutableDir()

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <string>
#include <vector>

class RecentProjects {
public:
    static constexpr size_t kMax = 10;

    /** @brief Read the list. Projects that are skipped or whose folder is missing stay in the file but not in Get(). */
    void Load() {
        m_All.clear();
        m_Latest.clear();
        m_CanSave = true;
        const fs::path file = File();
        if (!file.empty() && fs::exists(file)) {
            try {
                for (const auto& node : YAML::LoadFile(file.string())["Recent"]) {
                    const fs::path p = node.as<std::string>();
                    if (IsShippedSample(p)) continue;
                    m_All.push_back(p);
                    if (IsInReadOnlyInstall(p)) WarnSkipped(p);
                    else if (m_Latest.empty()) m_Latest = p;
                }
            } catch (const std::exception& e) {
                // The next save replaces the file, so keep what could not be read.
                const fs::path backup = Echelon::BackupFile(file);
                m_CanSave = !backup.empty();
                ECHELON_LOG_WARN("[RecentProjects] Can't read all of '{}': {}. {}", file.string(), e.what(),
                                 m_CanSave ? "A copy is kept as " + backup.string() : std::string("It is left as it is"));
            }
        }
        FindVisible();
    }

    /** @brief Move (or insert) a project folder to the top of the list and save. */
    void Add(const fs::path& projectDir) {
        const fs::path dir = fs::absolute(projectDir).lexically_normal();
        if (IsShippedSample(dir)) return;
        if (IsInReadOnlyInstall(dir)) { WarnSkipped(dir); return; }
        std::erase(m_All, dir);
        m_All.insert(m_All.begin(), dir);
        if (m_All.size() > kMax) m_All.resize(kMax);
        FindVisible();
        Save();
    }

    void Clear() { m_All.clear(); m_Visible.clear(); Save(); }

    /** @brief The projects that can be opened now, latest first. */
    const std::vector<fs::path>& Get() const { return m_Visible; }

    /** @brief The project opened last according to Load(), even if its folder is gone now; may be empty. */
    const fs::path& Latest() const { return m_Latest; }

private:
    static bool IsBelow(const fs::path& path, const fs::path& folder) {
        std::error_code ec;
        return Echelon::IsInside(fs::weakly_canonical(path, ec), folder);
    }

    // The sample beside the executable: without a project, the editor opens the user's own copy instead.
    static bool IsShippedSample(const fs::path& dir) {
        return IsBelow(dir, Echelon::RendererLoader::ExecutableDir() / "DefaultProject");
    }

    // Such a folder can be mounted somewhere else at the next launch (AppImage), so a path into it is no use.
    static bool IsInReadOnlyInstall(const fs::path& dir) {
        const fs::path install = Echelon::RendererLoader::ExecutableDir();
        return IsBelow(dir, install) && !Echelon::IsWritable(install);
    }

    static void WarnSkipped([[maybe_unused]] const fs::path& dir) {
        ECHELON_LOG_WARN("[RecentProjects] Skipping '{}': it is in the editor's own folder, which is read-only", dir.string());
    }

    static fs::path File() {
        const fs::path dir = OS::GetUserConfigDir();
        return dir.empty() ? fs::path{} : dir / "recent.yaml";
    }

    void FindVisible() {
        m_Visible.clear();
        std::error_code ec;
        for (const auto& p : m_All)
            if (m_Visible.size() < kMax && fs::is_directory(p, ec) && !IsInReadOnlyInstall(p)) m_Visible.push_back(p);
    }

    void Save() const {
        const fs::path file = File();
        if (file.empty() || !m_CanSave) return;
        YAML::Emitter out;
        out << YAML::BeginMap << YAML::Key << "Recent" << YAML::Value << YAML::BeginSeq;
        for (const auto& p : m_All) out << p.string();
        out << YAML::EndSeq << YAML::EndMap;
        if (!Echelon::WriteFileAtomic(file, std::string(out.c_str()) + '\n')) {
            ECHELON_LOG_WARN("[RecentProjects] Couldn't write '{}'", file.string());
        }
    }

    std::vector<fs::path> m_All;       // as in the file
    std::vector<fs::path> m_Visible;
    fs::path              m_Latest;
    bool                  m_CanSave = true;
};
