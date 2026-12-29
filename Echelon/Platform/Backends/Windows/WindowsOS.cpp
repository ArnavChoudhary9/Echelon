#include "Platform/OS.hpp"

#if defined(ECHELON_PLATFORM_WINDOWS)

#include "Core/Log.hpp"

// shortcut: Windows backend not implemented yet (Linux first); fill in when porting.
namespace Echelon::OS {

    fs::path GetUserConfigDir() {
        ECHELON_LOG_WARN("[OS] GetUserConfigDir not implemented on Windows");
        return {};
    }

    fs::path GetUserCacheDir() {
        ECHELON_LOG_WARN("[OS] GetUserCacheDir not implemented on Windows");
        return {};
    }

    bool Relaunch(const std::vector<std::string>&) {
        ECHELON_LOG_ERROR("[OS] Relaunch not implemented on Windows");
        return false;
    }

}

#endif // ECHELON_PLATFORM_WINDOWS
