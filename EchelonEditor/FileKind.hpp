#pragma once

/**
 * @file FileKind.hpp
 * @brief What the Content Browser shows for a file: decided by its extension only.
 */

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

enum class FileKind { File, Folder, Scene, Mesh, Material, MaterialTemplate, Pipeline, Shader, Image, Font, Project, Script };

struct FileKindInfo {
    const char* Icon;    ///< EditorResources/Icons/Flat/<Icon>.png
    const char* Label;   ///< for the user
};

/// Indexed by FileKind.
inline constexpr std::array<FileKindInfo, 12> kFileKinds{ {
    { "file",              "File"              },
    { "folder",            "Folder"            },
    { "scene",             "Scene"             },
    { "mesh",              "Mesh"              },
    { "material",          "Material"          },
    { "material_template", "Material template" },
    { "pipeline",          "Render pipeline"   },
    { "shader",            "Shader"            },
    { "image",             "Image"             },
    { "font",              "Font"              },
    { "project",           "Project"           },
    { "shader",            "Script"            },
} };

inline const FileKindInfo& Info(FileKind kind) { return kFileKinds[static_cast<size_t>(kind)]; }

/** @brief The kind of a file with this extension (".png"); upper and lower case are the same. */
inline FileKind FileKindOf(std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto is = [&](std::initializer_list<const char*> list) {
        return std::find(list.begin(), list.end(), ext) != list.end();
    };
    if (is({ ".ehscene" }))                 return FileKind::Scene;
    if (is({ ".obj", ".fbx", ".gltf" }))    return FileKind::Mesh;
    if (is({ ".ehmaterial" }))              return FileKind::Material;
    if (is({ ".ehmaterialtype" }))          return FileKind::MaterialTemplate;
    if (is({ ".ehpipeline" }))              return FileKind::Pipeline;
    if (is({ ".slang", ".glsl", ".hlsl" })) return FileKind::Shader;
    if (is({ ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".psd", ".gif", ".hdr" })) return FileKind::Image;   // what TextureImporter reads
    if (is({ ".ttf", ".otf" }))             return FileKind::Font;
    if (is({ ".ehproj" }))                  return FileKind::Project;
    if (is({ ".as" }))                      return FileKind::Script;
    return FileKind::File;
}
