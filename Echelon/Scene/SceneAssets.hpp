#pragma once

/**
 * @file SceneAssets.hpp
 * @brief Resolves the asset references of a scene's components, so renderers only read the result.
 */

#include "Core/Base.hpp"
#include "Core/UUID.hpp"

#include <string>

namespace Echelon {

    class Scene;
    class ScriptAsset;
    class Material;
    class Mesh;

    /** @brief The script of a ScriptSlot, by handle or else by source (which then heals @p handle). */
    Ref<ScriptAsset> ResolveScript(UUID& handle, const std::string& source, bool logMissing = true);

    /** @brief The same for a mesh or material reference; a missing source is not logged. */
    Ref<Mesh>     ResolveMesh(UUID& handle, const std::string& source);
    Ref<Material> ResolveMaterial(UUID& handle, const std::string& source);

    /** @brief A file asset's path under the project's Assets folder; empty for built-ins and unknown handles. */
    std::string AssetSource(const UUID& handle);

    /**
     * @brief Fill MeshComponent::RuntimeMesh and MaterialComponent::RuntimeMaterial for every entity.
     *
     * Tries the handle, then the readable source, whose handle the component adopts. Each reference
     * is tried at most once per AssetManager epoch, so a failure is not logged every frame. Called
     * before every render; when nothing changed it only compares epochs.
     */
    void ResolveSceneAssets(Scene& scene);

} // namespace Echelon
