#include "FileUtils.hpp"
#include "Core/Log.hpp"
#include "Core/Version.hpp"
#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>

#ifdef _WIN32
    #include <io.h>
#else
    #include <unistd.h>
#endif

namespace Echelon {

    fs::path FollowSymlinks(fs::path path) {
        std::error_code ec;
        for (int hops = 0; hops < 40 && fs::is_symlink(path, ec); ++hops) {
            const fs::path target = fs::read_symlink(path, ec);
            if (ec) break;
            path = path.parent_path() / target;   // an absolute target replaces the whole path
        }
        return path;
    }

    bool IsInside(const fs::path& path, const fs::path& directory) {
        if (directory.empty()) return false;
        return std::mismatch(directory.begin(), directory.end(), path.begin(), path.end()).first == directory.end();
    }

    bool IsWritable(const fs::path& path) {
#ifdef _WIN32
        return ::_waccess(path.c_str(), 2) == 0;
#else
        return ::access(path.c_str(), W_OK) == 0;   // the permission bits don't show a read-only mount
#endif
    }

    bool WriteFileAtomic(const fs::path& path, std::string_view text) {
        std::error_code ec;
        const fs::path target = FollowSymlinks(path);
        const fs::file_status old = fs::symlink_status(target, ec);
        const bool replacing = fs::exists(old);
        if (replacing) {
            if (!fs::is_regular_file(old)) return false;
            // rename() would replace a read-only file, which a plain write refuses.
            constexpr auto writeBits = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
            if ((old.permissions() & writeBits) == fs::perms::none) return false;
        }

        fs::path temp = target;
        temp += kTempFileExtension;
        // Left by a crashed save, or a planted link that opening would write through.
        fs::remove(temp, ec);

        std::ofstream out(temp);
        if (!out) return false;
        bool ok = true;
        if (replacing) {
            fs::permissions(temp, old.permissions(), ec);
            ok = !ec;
        }
        out << text;
        out.close();
        // shortcut: no fsync, so a power cut right after a save can still lose it; add one if that is ever reported.
        if (ok && out) {
            fs::rename(temp, target, ec);
            if (!ec) return true;
        }
        fs::remove(temp, ec);
        return false;
    }

    bool CopyWritable(const fs::path& from, const fs::path& to, std::error_code& ec) {
        if (!fs::copy_file(from, to, ec)) return false;
        fs::permissions(to, fs::perms::owner_write, fs::perm_options::add, ec);
        return !ec;
    }

    std::optional<size_t> HashFile(const fs::path& path) {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) return std::nullopt;   // opening a pipe would hang
        std::ifstream in(path, std::ios::binary);
        if (!in) return std::nullopt;
        const std::string text{ std::istreambuf_iterator<char>(in), {} };
        if (in.bad()) return std::nullopt;
        return std::hash<std::string>{}(text);
    }

    bool KeepUnknownVersion(const fs::path& path, std::optional<size_t> known) {
        std::error_code ec;
        if (!fs::exists(path, ec)) return true;
        if (known && HashFile(path) == known) return true;

        const fs::path backup = BackupFile(path);
        if (backup.empty()) {
            ECHELON_LOG_ERROR("[File] Not saved: {} was changed by another program and could not be backed up",
                              path.string());
            return false;
        }
        // Not only foreign changes: restored work never read the file it replaces.
        ECHELON_LOG_WARN("[File] The version of {} that is being replaced is kept as {}",
                         path.string(), backup.string());
        return true;
    }

    static bool IsNewer(const YAML::Node& root, int supported) {
        if (!root.IsMap()) return false;
        const YAML::Node version = root["Version"];
        if (!version) return false;
        int number = 0;   // one that can't be read is not one of ours, so it counts as newer
        return !version.IsScalar() || !YAML::convert<int>::decode(version, number) || number > supported;
    }

    bool WarnIfNewer(const YAML::Node& root, const fs::path& path, int supported) {
        if (!IsNewer(root, supported)) return false;
        ECHELON_LOG_WARN("[File] {} was saved by a newer version of Echelon: parts of it may be ignored. "
                         "Saving over it keeps a .bak copy", path.string());
        return true;
    }

    bool BackupIfNewer(const fs::path& path, int supported) {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) return true;
        try {
            if (!IsNewer(YAML::LoadFile(path.string()), supported)) return true;
        } catch (const YAML::Exception&) {
            return true;   // not readable as any version
        }

        const fs::path backup = BackupFile(path);
        if (backup.empty()) {
            ECHELON_LOG_ERROR("[File] Not saved: {} is from a newer version of Echelon and could not be backed up",
                              path.string());
            return false;
        }
        ECHELON_LOG_WARN("[File] {} is from a newer version of Echelon; it is kept as {}",
                         path.string(), backup.string());
        return true;
    }

    static bool SameContent(const fs::path& a, const fs::path& b) {
        std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
        using It = std::istreambuf_iterator<char>;
        return fa && fb && std::equal(It(fa), It(), It(fb), It());
    }

    fs::path BackupFile(const fs::path& file) {
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) return {};
        for (int i = 0; i < 1000; ++i) {
            fs::path backup = file;
            backup += i == 0 ? std::string(".bak") : ".bak" + std::to_string(i);
            const fs::file_status status = fs::symlink_status(backup, ec);
            if (fs::exists(status)) {
                // Reuse it, or every launch with the same broken file would add a copy.
                if (fs::is_regular_file(status) && SameContent(file, backup)) return backup;
                continue;
            }
            if (fs::copy_file(file, backup, ec)) return backup;
            fs::remove(backup, ec);   // a partial copy
            return {};
        }
        return {};
    }

} // namespace Echelon
