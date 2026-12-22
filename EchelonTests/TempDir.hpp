#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

/** @brief A fresh directory under the system temp folder, deleted when it goes out of scope. */
class TempDir {
public:
    TempDir() {
        static std::atomic<int> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        m_Path = std::filesystem::temp_directory_path() /
                 ("EchelonTests-" + std::to_string(stamp) + "-" + std::to_string(counter++));
        std::filesystem::create_directories(m_Path);
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(m_Path, ec); }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& Path() const { return m_Path; }

    /** @brief Write `text` to `name` inside the directory; returns the full path. */
    std::filesystem::path Write(const std::string& name, const std::string& text) const {
        const auto file = m_Path / name;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
        return file;
    }

private:
    std::filesystem::path m_Path;
};
