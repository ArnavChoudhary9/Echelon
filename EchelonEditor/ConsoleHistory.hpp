#pragma once

/**
 * @file ConsoleHistory.hpp
 * @brief Lines typed into the Console, persisted per user in
 *        <OS::GetUserConfigDir()>/console_history, one per line, oldest first.
 */

#include "Echelon/Platform/OS.hpp"

#include <fstream>
#include <string>
#include <vector>

class ConsoleHistory {
public:
    static constexpr size_t kMax = 100;

    void Load() {
        m_Lines.clear();
        const fs::path file = File();
        if (file.empty()) return;
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);)
            if (!line.empty()) m_Lines.push_back(std::move(line));
        Trim();
    }

    /** @brief Append a line (unless it repeats the previous one) and save. */
    void Add(const std::string& line) {
        if (!m_Lines.empty() && m_Lines.back() == line) return;
        m_Lines.push_back(line);
        Trim();
        Save();
    }

    const std::vector<std::string>& Get() const { return m_Lines; }

private:
    static fs::path File() {
        const fs::path dir = OS::GetUserConfigDir();
        return dir.empty() ? fs::path{} : dir / "console_history";
    }

    void Trim() {
        if (m_Lines.size() > kMax) m_Lines.erase(m_Lines.begin(), m_Lines.end() - kMax);
    }

    void Save() const {
        const fs::path file = File();
        if (file.empty()) return;
        std::ofstream out(file);
        for (const auto& line : m_Lines) out << line << '\n';
    }

    std::vector<std::string> m_Lines;
};
