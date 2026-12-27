#pragma once

/**
 * @file SceneAssets.hpp
 * @brief Resolves the asset references of a scene's components, so renderers only read the result.
 */

namespace Echelon {

    class Scene;

    /**
     * @brief Fill MeshComponent::RuntimeMesh and MaterialComponent::RuntimeMaterial for every entity.
     *
     * Tries the handle, then the readable source, whose handle the component adopts. Each reference
     * is tried at most once per AssetManager epoch, so a failure is not logged every frame. Called
     * before every render; when nothing changed it only compares epochs.
     */
    void ResolveSceneAssets(Scene& scene);

} // namespace Echelon
