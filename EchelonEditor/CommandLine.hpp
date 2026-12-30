#pragma once

/**
 * @file CommandLine.hpp
 * @brief The editor's command line: [project], --help or --version.
 */

#include "Echelon/Application/Application.hpp"
#include "Echelon/Core/Version.hpp"

#include <optional>
#include <ostream>
#include <string_view>

/** @brief Answers or refuses options. Returns the exit code, or nothing if the editor should start. */
inline std::optional<int> CheckEditorArgs(const Echelon::ApplicationCommandLineArgs& args,
                                          std::ostream& out, std::ostream& err) {
    for (int i = 1; i < args.GetArgCount(); ++i) {
        const std::string_view arg = args.GetArg(i);
        if (arg.empty()) {
            err << "The project path is empty. Try --help.\n";
            return 2;
        }
        if (arg == "--help") {
            out << "Usage: EchelonEditor [project]\n\n"
                   "  project      a project folder or .ehproj file, created if it doesn't exist;\n"
                   "               without it, the most recent project or a copy of the sample opens\n"
                   "  --help       show this text\n"
                   "  --version    show the version\n";
            return 0;
        }
        if (arg == "--version") {
            out << "Echelon Editor " << Echelon::kVersion << '\n';
            return 0;
        }
        if (arg.starts_with('-')) {
            err << "Unknown option '" << arg << "'. Try --help. (For a folder with that name, type ./" << arg << ")\n";
            return 2;
        }
    }
    return std::nullopt;
}
