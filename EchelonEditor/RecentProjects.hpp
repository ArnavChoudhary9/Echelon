#pragma once

/**
 * @file RecentProjects.hpp
 * @brief Most-recently-opened projects, persisted per user in
 *        <OS::GetUserConfigDir()>/recent.yaml (~/.config/Echelon/recent.yaml on Linux).
 */

#include "Echelon/Platform/OS.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>
#include <vector>

class RecentProjects {
public:
    static constexpr size_t kMax = 10;

    /** @brief Read the list, dropping projects whose folder no longer exists. */
    void Load() {
        m_Paths.clear();
        const fs::path file = File();
        if (file.empty() || !fs::exists(file)) return;
        try {
            for (const auto& node : YAML::LoadFile(file.string())["Recent"]) {
                fs::path p = node.as<std::string>();
                std::error_code ec;
                if (fs::is_directory(p, ec) && m_Paths.size() < kMax) m_Paths.push_back(p);
            }
        } catch (const std::exception& e) {
            ECHELON_LOG_WARN("[RecentProjects] Ignoring unreadable '{}': {}", file.string(), e.what());
        }
    }

    /** @brief Move (or insert) a project folder to the top of the list and save. */
    void Add(const fs::path& projectDir) {
        const fs::path dir = fs::absolute(projectDir).lexically_normal();
        std::erase(m_Paths, dir);
        m_Paths.insert(m_Paths.begin(), dir);
        if (m_Paths.size() > kMax) m_Paths.resize(kMax);
        Save();
    }

    void Clear() { m_Paths.clear(); Save(); }

    const std::vector<fs::path>& Get() const { return m_Paths; }

private:
    static fs::path File() {
        const fs::path dir = OS::GetUserConfigDir();
        return dir.empty() ? fs::path{} : dir / "recent.yaml";
    }

    void Save() const {
        const fs::path file = File();
        if (file.empty()) return;
        YAML::Emitter out;
        out << YAML::BeginMap << YAML::Key << "Recent" << YAML::Value << YAML::BeginSeq;
        for (const auto& p : m_Paths) out << p.string();
        out << YAML::EndSeq << YAML::EndMap;
        std::ofstream(file) << out.c_str() << '\n';
    }

    std::vector<fs::path> m_Paths;
};
