#pragma once

/**
 * @file OS.hpp
 * @brief Small OS services with a cross-platform API.
 *
 * Backends (one compiled per OS, selected by removefiles in premake):
 *   Linux   → Platform/Backends/Linux/LinuxOS.cpp
 *   Windows → Platform/Backends/Windows/WindowsOS.cpp   (stub for now)
 *   macOS   → Platform/Backends/MacOS/MacOSOS.cpp       (stub for now)
 */

#include "Core/Base.hpp"

#include <string>
#include <vector>

namespace Echelon::OS {

    /**
     * @brief Per-user config folder for Echelon (created if missing).
     *        Linux: $XDG_CONFIG_HOME/Echelon or ~/.config/Echelon. Empty path on failure.
     */
    fs::path GetUserConfigDir();

    /** @brief Per-user folder for files that can be made again, not created here.
     *         Linux: $XDG_CACHE_HOME/Echelon or ~/.cache/Echelon. Empty path on failure. */
    fs::path GetUserCacheDir();

    /**
     * @brief Replace the current process with a fresh run of the same executable.
     *        Call only after the Application is destroyed (see EntryPoint.cpp).
     * @param args Arguments after argv[0].
     * @return Only returns (false) on failure.
     */
    bool Relaunch(const std::vector<std::string>& args);

}
