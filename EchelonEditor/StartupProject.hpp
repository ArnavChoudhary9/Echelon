#pragma once

/**
 * @file StartupProject.hpp
 * @brief What the editor opens without a project argument.
 */

#include "RecentProjects.hpp"

#include "Echelon/Console/Console.hpp"
#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Core/UUID.hpp"
#include "Echelon/Logger/LogBuffer.hpp"
#include "Echelon/Platform/OS.hpp"
#include "Echelon/Project/Project.hpp"

/** @brief Copy the shipped sample project to @p target, completely or not at all. */
inline bool CopySampleProject(const fs::path& sample, const fs::path& target) {
    // Renamed into place at the end: a half copied project would be opened as it is next time.
    const fs::path temp = target.string() + "." + Echelon::UUID().ToString() + Echelon::kTempFileExtension;
    std::error_code ec;
    fs::create_directory(temp, ec);
    bool ok = !ec;
    // Not fs::copy: it gives new folders the mode of a read-only original and then can't fill them.
    for (fs::recursive_directory_iterator it(sample, ec), end; ok && !ec && it != end; it.increment(ec)) {
        const fs::path to = temp / it->path().lexically_relative(sample);
        std::error_code failed;
        if (it->is_directory(failed)) fs::create_directory(to, failed);
        else Echelon::CopyWritable(it->path(), to, failed);
        ok = !failed;
    }
    if (ok && !ec) fs::rename(temp, target, ec);
    if (ok && !ec) return true;
    fs::remove_all(temp, ec);
    return fs::exists(target, ec);   // another editor was faster
}

/** @brief Where New Project starts: beside the current project, but never in the editor's or the sample's folder. */
inline fs::path NewProjectLocation(const fs::path& current, const fs::path& editorDir, const fs::path& sample,
                                   const fs::path& home) {
    std::error_code ec;
    const auto real = [&ec](const fs::path& p) { return p.empty() ? p : fs::weakly_canonical(p, ec); };
    const bool shipped = current.empty() || Echelon::IsInside(real(current), real(editorDir))
                                         || Echelon::IsInside(real(current), real(sample));
    if (shipped && !home.empty()) return home;
    return current.empty() ? fs::current_path(ec) : current.parent_path();
}

/**
 * @brief Open the most recent project; if there is none or it can't be loaded, the user's own copy
 *        of the shipped sample, made on first use and never overwritten.
 */
inline Echelon::Ref<Echelon::Project> OpenStartupProject(const fs::path& sample) {
    using namespace Echelon;
    RecentProjects recent;
    recent.Load();
    if (const fs::path& latest = recent.Latest(); !latest.empty()) {
        if (auto project = Project::Open(latest)) return project;
        Console::Print(LogLevel::Warn, "Couldn't open the most recent project " + latest.string() +
                                       "; opening the sample project instead.");
    }

    std::error_code ec;
    const fs::path data = OS::GetUserDataDir();
    if (data.empty()) return Project::LoadOrCreate(sample);

    const fs::path mine = data / "DefaultProject";
    bool ready = fs::is_directory(mine, ec);
    // symlink_status: a file or dangling link in the way is not ours to replace.
    if (!ready && !fs::exists(fs::symlink_status(mine, ec)))
        ready = !fs::exists(sample, ec) || CopySampleProject(sample, mine);
    if (ready)
        if (auto project = Project::LoadOrCreate(mine)) return project;

    Console::Print(LogLevel::Error, "Couldn't open or create your copy of the sample project at " + mine.string() +
                                    "; opening the original, which may be read-only.");
    return Project::LoadOrCreate(sample);
}
