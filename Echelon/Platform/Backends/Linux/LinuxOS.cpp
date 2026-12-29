#include "Platform/OS.hpp"

#if defined(ECHELON_PLATFORM_LINUX)

#include "Core/Log.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace Echelon::OS {

    fs::path GetUserConfigDir() {
        fs::path base;
        if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
            base = xdg;
        else if (const char* home = std::getenv("HOME"); home && *home)
            base = fs::path(home) / ".config";
        else
            return {};

        std::error_code ec;
        fs::create_directories(base / "Echelon", ec);
        return ec ? fs::path{} : base / "Echelon";
    }

    fs::path GetUserCacheDir() {
        if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) return fs::path(xdg) / "Echelon";
        if (const char* home = std::getenv("HOME"); home && *home) return fs::path(home) / ".cache" / "Echelon";
        return {};
    }

    bool Relaunch(const std::vector<std::string>& args) {
        // argv[0] = the real binary path (keeps ps / logs readable); exec via /proc/self/exe.
        std::error_code ec;
        const std::string self = fs::read_symlink("/proc/self/exe", ec).string();
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(ec ? "/proc/self/exe" : self.c_str()));
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);

        ::execv("/proc/self/exe", argv.data());
        // The logger is already shut down here (see EntryPoint.cpp), so use stderr.
        std::fprintf(stderr, "[OS] Relaunch failed: %s\n", std::strerror(errno));
        return false;
    }

}

#endif // ECHELON_PLATFORM_LINUX
