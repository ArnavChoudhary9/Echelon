#include "Scene/SceneAssets.hpp"

#include "Asset/AssetManager.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Script/ScriptAsset.hpp"
#include "Core/Log.hpp"
#include "ECS/Components.hpp"
#include "Project/Project.hpp"
#include "Renderer/RendererService.hpp"
#include "Scene/Scene.hpp"

#include <utility>

namespace Echelon {

    template<class T>
    static Ref<T> Resolve(UUID& handle, const std::string& source, bool logMissing = true) {
        auto& assets = AssetManager::Get();
        if (auto asset = assets.GetAssetAs<T>(handle))
            return asset;

        // Self-heal: a persisted handle the registry no longer knows (its .meta was removed, or the
        // asset was renamed) falls back to the readable source and adopts the corrected handle.
        const UUID healed = assets.GetHandle(source, logMissing);
        auto asset = assets.GetAssetAs<T>(healed);
        if (asset) handle = healed;
        return asset;
    }

    Ref<ScriptAsset> ResolveScript(UUID& handle, const std::string& source, bool logMissing) {
        return Resolve<ScriptAsset>(handle, source, logMissing);
    }

    Ref<Mesh> ResolveMesh(UUID& handle, const std::string& source) {
        return Resolve<Mesh>(handle, source, false);
    }

    Ref<Material> ResolveMaterial(UUID& handle, const std::string& source) {
        return Resolve<Material>(handle, source, false);
    }

    std::string AssetSource(const UUID& handle) {
        const fs::path file = AssetManager::Get().GetFilePath(handle);
        const auto project = Project::GetActive();
        if (file.empty() || !project) return {};
        std::error_code ec;
        return file.lexically_relative(fs::canonical(project->GetAssetsDirectory(), ec)).generic_string();
    }

    void ResolveSceneAssets(Scene& scene) {
        auto registry = scene.GetEntityRegistry().lock();
        if (!registry) return;
        const uint64_t epoch = AssetManager::Get().GetEpoch();

        // A new result bumps the component's version, so a renderer's draw list follows it.
        for (auto&& [entity, mc] : registry->view<MeshComponent>().each()) {
            if (mc.RuntimeMesh || mc.ResolveEpoch == epoch) continue;
            mc.ResolveEpoch = epoch;
            mc.RuntimeMesh  = Resolve<Mesh>(mc.MeshHandle, mc.MeshSource);
            if (mc.RuntimeMesh) mc.Invalidate();
        }

        for (auto&& [entity, mc] : registry->view<MaterialComponent>().each()) {
            if (mc.MaterialHandle.IsNull() && mc.MaterialSource.empty()) {
                mc.RuntimeMaterial = nullptr;   // or a cleared reference would keep its old material
                mc.ForeignRenderer.clear();
                mc.ResolveEpoch    = UINT64_MAX;   // so setting a reference again is tried at once
                continue;
            }
            if (mc.ResolveEpoch == epoch) continue;
            mc.ResolveEpoch = epoch;
            auto material = Resolve<Material>(mc.MaterialHandle, mc.MaterialSource);
            mc.ForeignRenderer.clear();
            // Another renderer's material is withheld, so it draws pink and nothing can edit or save it.
            if (material && !material->IsForSelectedRenderer()) {
                mc.ForeignRenderer = material->GetOwner();
                if (!material->ForeignLogged) {
                    ECHELON_LOG_WARN("[Material] '{}' belongs to renderer '{}', not '{}', which does not use it.",
                                     mc.MaterialSource, mc.ForeignRenderer, Renderer::Get().GetName());
                    material->ForeignLogged = true;
                }
                material = nullptr;
            }
            if (material != mc.RuntimeMaterial) mc.Invalidate();
            mc.RuntimeMaterial = std::move(material);
        }
    }

} // namespace Echelon
