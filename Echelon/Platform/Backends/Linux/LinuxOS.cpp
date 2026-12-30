#include "Platform/OS.hpp"

#if defined(ECHELON_PLATFORM_LINUX)

#include "Core/FileUtils.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sstream>
#include <unistd.h>

namespace Echelon::OS {

    static fs::path UserDir(const char* variable, const char* inHome) {
        fs::path base;
        if (const char* xdg = std::getenv(variable); xdg && *xdg == '/')   // the XDG spec ignores relative paths
            base = xdg;
        else if (const char* home = std::getenv("HOME"); home && *home)
            base = fs::path(home) / inHome;
        else
            return {};

        std::error_code ec;
        fs::create_directories(base / "Echelon", ec);
        return ec ? fs::path{} : base / "Echelon";
    }

    fs::path GetUserConfigDir() { return UserDir("XDG_CONFIG_HOME", ".config"); }
    fs::path GetUserDataDir()   { return UserDir("XDG_DATA_HOME", ".local/share"); }
    fs::path GetUserStateDir()  { return UserDir("XDG_STATE_HOME", ".local/state"); }
    fs::path GetUserCacheDir()  { return UserDir("XDG_CACHE_HOME", ".cache"); }

    /** @brief Remove what the AppImage runtime set, and every path into its mount (e.g. in LD_LIBRARY_PATH). */
    static void LeaveAppImage(const fs::path& mount) {
        std::vector<std::string> variables;
        for (char** v = environ; *v; ++v) variables.emplace_back(*v);
        for (const char* name : { "APPIMAGE", "APPDIR", "ARGV0", "OWD" }) ::unsetenv(name);

        const fs::path realMount = fs::canonical(mount);
        for (const std::string& variable : variables) {
            const size_t equals = variable.find('=');
            if (equals == std::string::npos) continue;
            const std::string name = variable.substr(0, equals);
            std::istringstream entries(variable.substr(equals + 1));
            std::string kept;
            bool changed = false;
            for (std::string entry; std::getline(entries, entry, ':');) {
                const fs::path path = fs::path(entry).lexically_normal();
                if (IsInside(path, mount) || IsInside(path, realMount)) { changed = true; continue; }
                if (!entry.empty()) kept += (kept.empty() ? "" : ":") + entry;   // an empty one means the current folder
            }
            if (!changed) continue;
            if (kept.empty()) ::unsetenv(name.c_str());
            else ::setenv(name.c_str(), kept.c_str(), 1);
        }

        // An inherited descriptor would keep the old mount alive as long as the new process.
        std::error_code ec;
        for (fs::directory_iterator it("/proc/self/fd", ec), end; !ec && it != end; it.increment(ec))
            if (const int fd = std::atoi(it->path().filename().c_str()); fd > 2) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    }

    bool Relaunch(const std::vector<std::string>& args) {
        // argv[0] = the real binary path (keeps ps / logs readable); exec via /proc/self/exe.
        std::error_code ec;
        std::string self = fs::read_symlink("/proc/self/exe", ec).string();
        if (ec) self = "/proc/self/exe";
        std::string target = "/proc/self/exe";

        // Another AppImage (a terminal, say) can have left its variables: they count only if we run from that mount.
        const char* image = std::getenv("APPIMAGE");
        const char* mount = std::getenv("APPDIR");
        if (image && mount && fs::is_regular_file(image, ec) && IsInside(self, fs::canonical(mount, ec))) {
            self = target = image;
            fs::path folder = fs::path(mount).lexically_normal();
            if (!folder.has_filename()) folder = folder.parent_path();   // a trailing slash
            LeaveAppImage(folder);
        }

        std::vector<char*> argv;
        argv.push_back(self.data());
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);

        ::execv(target.c_str(), argv.data());
        // The logger is already shut down here (see EntryPoint.cpp), so use stderr.
        std::fprintf(stderr, "[OS] Relaunch failed: %s\n", std::strerror(errno));
        return false;
    }

}

#endif // ECHELON_PLATFORM_LINUX
