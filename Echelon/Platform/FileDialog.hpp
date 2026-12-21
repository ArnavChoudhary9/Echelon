#pragma once

/**
 * @file FileDialog.hpp
 * @brief OS-native file / folder pickers with a cross-platform API.
 *
 * Backed by nativefiledialog-extended (Vendor/nfd), which picks the OS backend:
 *   Linux   → xdg-desktop-portal over D-Bus (GNOME/KDE file chooser, X11 or Wayland)
 *   Windows → IFileDialog
 *   macOS   → NSOpenPanel / NSSavePanel
 *
 * Every call BLOCKS until the user closes the dialog. Calls are safe from any
 * thread (serialised internally), so UI code should run them via std::async and
 * poll the future each frame to keep the window responsive.
 */

#include "Core/Base.hpp"

#include <string>
#include <vector>

namespace Echelon::FileDialog {

    enum class DialogStatus { Ok, Cancelled, Error };

    struct Result {
        DialogStatus Status = DialogStatus::Cancelled;
        fs::path     Path;    ///< Chosen path when Status == Ok.
        std::string  Error;   ///< Backend message when Status == Error (e.g. no portal running).

        explicit operator bool() const { return Status == DialogStatus::Ok; }
    };

    /** @brief A file-type filter, e.g. { "Echelon project", "ehproj" } or { "Images", "png,jpg" }. */
    struct Filter {
        std::string Name;
        std::string Extensions;   ///< Comma-separated, no dots or wildcards.
    };

    Result PickFolder(const fs::path& defaultPath = {});
    Result OpenFile(const std::vector<Filter>& filters = {}, const fs::path& defaultPath = {});
    Result SaveFile(const std::vector<Filter>& filters = {}, const fs::path& defaultPath = {},
                    const std::string& defaultName = {});

}
