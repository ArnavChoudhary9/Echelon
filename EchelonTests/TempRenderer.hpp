#pragma once

#include "Echelon/Renderer/RendererLoader.hpp"

#include <fstream>
#include <string>

/** @brief <exe>/Renderers/<name>/ with a stand-in library, removed when it goes out of scope.
 *         Pass `library` to make the library a link to that file, so it can really be loaded. */
class TempRenderer {
public:
    explicit TempRenderer(const std::string& name, const std::filesystem::path& library = {})
        : m_Folder(Echelon::RendererLoader::RenderersDir() / name) {
        const auto file = Echelon::RendererLoader::ResolveLibraryPath(name);
        std::filesystem::remove_all(m_Folder);
        std::filesystem::create_directories(m_Folder / "Shaders");
        if (library.empty()) std::ofstream(file) << "not a library";
        else std::filesystem::create_symlink(library, file);   // a link, because a copy would be a second engine
    }
    ~TempRenderer() { std::error_code ec; std::filesystem::remove_all(m_Folder, ec); }
    TempRenderer(const TempRenderer&) = delete;
    TempRenderer& operator=(const TempRenderer&) = delete;

    const std::filesystem::path& Folder() const { return m_Folder; }

private:
    std::filesystem::path m_Folder;
};
