#pragma once

/**
 * @file ScriptFiles.hpp
 * @brief The Content Browser's work on `.as` files: a new one from a template, and opening one.
 */

#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Platform/OS.hpp"
#include "Echelon/Project/Project.hpp"
#include "MaterialEdits.hpp"   // WriteInProject

#include <algorithm>
#include <cctype>
#include <string>

inline std::string ScriptTemplate(const std::string& className) {
    return "// Public variables show in the Inspector and are saved with the scene.\n"
           "class " + className + " {\n"
           "    float speed = 1.0f;\n"
           "\n"
           "    void OnStart() {\n"
           "    }\n"
           "\n"
           "    void OnUpdate(float dt) {\n"
           "    }\n"
           "}\n";
}

/** @brief Write a new script under the project's Assets/Scripts/ and set @p created. Empty, or why not. */
inline std::string CreateScript(Echelon::fs::path& created) {
    namespace fs = Echelon::fs;
    const auto project = Echelon::Project::GetActive();
    if (!project) return "No script was created: no project is open.";
    const fs::path folder = project->GetAssetsDirectory() / "Scripts";
    std::error_code ec;
    created = folder / "NewScript.as";
    for (int i = 1; fs::exists(fs::symlink_status(created, ec)); ++i)
        created = folder / ("NewScript" + std::to_string(i) + ".as");
    return WriteInProject(created, [&] {
        fs::create_directories(folder, ec);
        return Echelon::WriteFileAtomic(created, ScriptTemplate(created.stem().string()));
    });
}

/** @brief Open a script of this project in the system's text editor. Empty, or why not. */
inline std::string OpenScript(const Echelon::fs::path& file) {
    namespace fs = Echelon::fs;
    const auto project = Echelon::Project::GetActive();
    std::error_code ec;
    // The real file: a link must not lead the editor to a file outside the project.
    const fs::path real = fs::canonical(file, ec);
    std::string extension = real.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!project || ec || extension != ".as" || !fs::is_regular_file(real, ec) || !project->UnconfirmedTarget(real).empty())
        return "Not opened: " + file.string() + " is not a script file of this project.";
    return Echelon::OS::OpenInTextEditor(real) ? std::string() : "Couldn't open " + file.string();
}
