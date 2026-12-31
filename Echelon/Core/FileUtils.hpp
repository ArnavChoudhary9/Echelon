#pragma once

/**
 * @file FileUtils.hpp
 * @brief Writing and backing up the user's files without losing the old content.
 */

#include "Core/Base.hpp"
#include "Core/Version.hpp"

#include <optional>
#include <string_view>
#include <system_error>

namespace YAML { class Node; }

namespace Echelon {

    /** @brief Extension of the temporary file a save writes beside its target. */
    inline constexpr const char* kTempFileExtension = ".ehtmp";

    /**
     * @brief The file @p path really names once symlinks are followed. Unlike
     *        fs::canonical this also works for a link whose target does not exist.
     */
    fs::path FollowSymlinks(fs::path path);

    /** @brief True if @p path is @p directory or below it, by name; both absolute, without ".." or links. */
    bool IsInside(const fs::path& path, const fs::path& directory);

    /** @brief True if this user can write to @p path; also false on a read-only file system. */
    bool IsWritable(const fs::path& path);

    /**
     * @brief Replace @p path with @p text, or leave it exactly as it was.
     *        Writes a temporary file beside the target, then renames it over the target.
     *        Keeps the permissions; a symlink stays a link and its real file is written.
     * @return false if anything failed (disk full, read-only, ...).
     */
    [[nodiscard]] bool WriteFileAtomic(const fs::path& path, std::string_view text);

    /** @brief Copy one shipped file for the user: writable even if the original is not. Never overwrites. */
    bool CopyWritable(const fs::path& from, const fs::path& to, std::error_code& ec);

    /** @brief Hash of the file's content; nothing if it can't be read. */
    std::optional<size_t> HashFile(const fs::path& path);

    /**
     * @brief Call before overwriting @p path: unless its content hash is @p known, it is backed up.
     * @return False if that fails; then nothing may be written.
     */
    [[nodiscard]] bool KeepUnknownVersion(const fs::path& path, std::optional<size_t> known);

    /** @brief Call after parsing a saved file: true, with a warning, if a newer format wrote it.
     *         @p supported is the newest version of this kind of file that this build reads. */
    bool WarnIfNewer(const YAML::Node& root, const fs::path& path, int supported = kFileVersion);

    /**
     * @brief Call before saving over @p path: a file in a newer format is backed up first, because
     *        saving drops what this build doesn't know.
     * @return False if that fails; then nothing may be written.
     */
    [[nodiscard]] bool BackupIfNewer(const fs::path& path, int supported = kFileVersion);

    /**
     * @brief Copy @p file to "<file>.bak" (".bak1", ... if taken; older backups are kept).
     *        An existing backup with the same content is reused.
     * @return The backup's path, or an empty path on failure.
     */
    [[nodiscard]] fs::path BackupFile(const fs::path& file);
}
