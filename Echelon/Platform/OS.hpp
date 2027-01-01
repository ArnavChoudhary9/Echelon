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

    /** @brief Same for the user's files that Echelon creates: $XDG_DATA_HOME or ~/.local/share. */
    fs::path GetUserDataDir();

    /** @brief Same for logs and traces: $XDG_STATE_HOME or ~/.local/state. */
    fs::path GetUserStateDir();

    /** @brief Same for files that can be made again: $XDG_CACHE_HOME or ~/.cache. */
    fs::path GetUserCacheDir();

    /** @brief The running executable's file; empty on failure. */
    fs::path ExecutablePath();

    /**
     * @brief Replace the current process with a fresh run of the same executable.
     *        Call only after the Application is destroyed (see EntryPoint.cpp).
     *        Inside an AppImage the AppImage file is started, because its mount goes away.
     * @param args Arguments after argv[0].
     * @return Only returns (false) on failure.
     */
    bool Relaunch(const std::vector<std::string>& args);

    /**
     * @brief Open @p file (an absolute path) in the user's editor for plain text files. No shell; the
     *        file is never run, whatever its name says. Inside an AppImage the editor gets the
     *        environment from before it.
     * @return false if nothing could be started (logged). A launcher that fails later only logs.
     */
    bool OpenInTextEditor(const fs::path& file);

}
