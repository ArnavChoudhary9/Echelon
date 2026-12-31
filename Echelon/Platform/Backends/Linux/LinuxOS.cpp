#include "Platform/OS.hpp"

#if defined(ECHELON_PLATFORM_LINUX)

#include "Core/FileUtils.hpp"
#include "Core/Log.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <thread>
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

    fs::path ExecutablePath() {
        std::error_code ec;
        return fs::read_symlink("/proc/self/exe", ec);
    }

    /** @brief The mount of the AppImage this process runs from; empty if it runs from none. */
    static fs::path AppImageMount() {
        // Another AppImage (a terminal, say) can have left its variables: they count only if we run from that mount.
        const char* image = std::getenv("APPIMAGE");
        const char* mount = std::getenv("APPDIR");
        std::error_code ec;
        const fs::path self = fs::read_symlink("/proc/self/exe", ec);
        if (!image || !mount || !fs::is_regular_file(image, ec) || !IsInside(self, fs::canonical(mount, ec))) return {};
        fs::path folder = fs::path(mount).lexically_normal();
        if (!folder.has_filename()) folder = folder.parent_path();   // a trailing slash
        return folder;
    }

    /** @brief The environment for another program: without what the AppImage runtime set, and every
     *         path into its mount (e.g. in LD_LIBRARY_PATH). As it is outside an AppImage. */
    static std::vector<std::string> ChildEnvironment(const fs::path& mount) {
        std::vector<std::string> result;
        std::error_code ec;
        const fs::path realMount = mount.empty() ? fs::path{} : fs::canonical(mount, ec);
        for (char** v = environ; *v; ++v) {
            const std::string variable = *v;
            const size_t equals = variable.find('=');
            if (mount.empty() || equals == std::string::npos) { result.push_back(variable); continue; }
            const std::string name = variable.substr(0, equals);
            if (name == "APPIMAGE" || name == "APPDIR" || name == "ARGV0" || name == "OWD") continue;
            std::istringstream entries(variable.substr(equals + 1));
            std::string kept;
            bool changed = false;
            for (std::string entry; std::getline(entries, entry, ':');) {
                const fs::path path = fs::path(entry).lexically_normal();
                if (IsInside(path, mount) || IsInside(path, realMount)) { changed = true; continue; }
                if (!entry.empty()) kept += (kept.empty() ? "" : ":") + entry;   // an empty one means the current folder
            }
            if (!changed) result.push_back(variable);
            else if (!kept.empty()) result.push_back(name + "=" + kept);
        }
        return result;
    }

    // An inherited descriptor would keep the AppImage's mount alive as long as the new program.
    static void CloseOnExec() {
        std::error_code ec;
        for (fs::directory_iterator it("/proc/self/fd", ec), end; !ec && it != end; it.increment(ec))
            if (const int fd = std::atoi(it->path().filename().c_str()); fd > 2) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    }

    static std::vector<char*> Pointers(std::vector<std::string>& strings) {
        std::vector<char*> pointers;
        for (std::string& string : strings) pointers.push_back(string.data());
        pointers.push_back(nullptr);
        return pointers;
    }

    bool Relaunch(const std::vector<std::string>& args) {
        // argv[0] = the real binary path (keeps ps / logs readable); exec via /proc/self/exe.
        std::error_code ec;
        std::string self = fs::read_symlink("/proc/self/exe", ec).string();
        if (ec) self = "/proc/self/exe";
        std::string target = "/proc/self/exe";

        const fs::path mount = AppImageMount();
        if (!mount.empty()) self = target = std::getenv("APPIMAGE");
        std::vector<std::string> environment = ChildEnvironment(mount);
        if (!mount.empty()) CloseOnExec();

        std::vector<std::string> arguments{ self };
        arguments.insert(arguments.end(), args.begin(), args.end());
        ::execve(target.c_str(), Pointers(arguments).data(), Pointers(environment).data());
        // The logger is already shut down here (see EntryPoint.cpp), so use stderr.
        std::fprintf(stderr, "[OS] Relaunch failed: %s\n", std::strerror(errno));
        return false;
    }

    /** @brief Start @p arguments[0] from PATH in its own session; its output goes to @p out if given. -1 on failure. */
    static pid_t Spawn(std::vector<std::string> arguments, int out = -1) {
        std::vector<std::string> environment = ChildEnvironment(AppImageMount());
        CloseOnExec();
        posix_spawn_file_actions_t actions;
        ::posix_spawn_file_actions_init(&actions);
        ::posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        if (out >= 0) ::posix_spawn_file_actions_adddup2(&actions, out, 1);
        ::posix_spawn_file_actions_addchdir_np(&actions, "/");   // not in a project's folder
        posix_spawnattr_t attributes;
        ::posix_spawnattr_init(&attributes);
        ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID);

        pid_t child = -1;
        const int error = ::posix_spawnp(&child, arguments[0].c_str(), &actions, &attributes,
                                         Pointers(arguments).data(), Pointers(environment).data());
        ::posix_spawn_file_actions_destroy(&actions);
        ::posix_spawnattr_destroy(&attributes);
        if (error == 0) return child;
        ECHELON_LOG_ERROR("[OS] Couldn't start {}: {}", arguments[0], std::strerror(error));
        return -1;
    }

    bool OpenInTextEditor(const fs::path& file) {
        // Not xdg-open: it goes by the file's type, and "*.as" is registered for something else.
        int pipe[2];
        if (::pipe2(pipe, O_CLOEXEC) != 0) return false;
        const pid_t query = Spawn({ "xdg-mime", "query", "default", "text/plain" }, pipe[1]);
        ::close(pipe[1]);
        std::string application;
        char buffer[256];
        for (ssize_t n; query > 0 && (n = ::read(pipe[0], buffer, sizeof buffer)) > 0;) application.append(buffer, n);
        ::close(pipe[0]);
        if (query > 0) ::waitpid(query, nullptr, 0);
        application.erase(std::min(application.find('\n'), application.size()));
        if (application.empty()) {
            ECHELON_LOG_ERROR("[OS] Couldn't open {}: no application is set for text files", file.string());
            return false;
        }

        const pid_t launcher = Spawn({ "gtk-launch", application, file.string() });
        if (launcher < 0) return false;
        std::thread([launcher, application] {   // reaps it, without holding up the frame
            int status = 0;
            if (::waitpid(launcher, &status, 0) == launcher && (!WIFEXITED(status) || WEXITSTATUS(status) != 0))
                ECHELON_LOG_ERROR("[OS] gtk-launch could not start {}", application);
        }).detach();
        return true;
    }

}

#endif // ECHELON_PLATFORM_LINUX
