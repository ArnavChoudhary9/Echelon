#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"
#include "Asset/AssetManager.hpp"
#include "Renderer/RendererService.hpp"

#include <memory>

namespace Echelon {

    // Materials saved before the `Renderer:` key existed were all made for Ray.
    static constexpr const char* kLegacyRenderer = "Ray";

    std::string Material::GetOwner() const {
        return RendererName.empty() ? kLegacyRenderer : RendererName;
    }

    std::string Material::SelectedRenderer() {
        return Renderer::Get().GetFile("Shaders").parent_path().filename().string();
    }

    bool Material::IsForSelectedRenderer() const {
        const std::string selected = SelectedRenderer();
        return selected.empty() || selected == GetOwner();   // no renderer installed: nothing draws anyway
    }

    Ref<MaterialTemplate> Material::GetTemplate() const {
        if (m_Template) return m_Template;

        auto& assets = AssetManager::Get();
        // The Inspector asks every frame, and each failed lookup logs: try once per epoch.
        if (m_FailedEpoch == assets.GetEpoch()) return nullptr;
        if (!TemplateHandle.IsNull())
            m_Template = assets.GetAssetAs<MaterialTemplate>(TemplateHandle);
        if (!m_Template && !TemplateSource.empty()) {
            UUID h = assets.GetHandle(TemplateSource);
            if (!h.IsNull()) m_Template = assets.GetAssetAs<MaterialTemplate>(h);
        }
        if (!m_Template) m_FailedEpoch = assets.GetEpoch();
        return m_Template;
    }

    const MaterialParam* Material::Resolve(const std::string& name) const {
        auto it = Params.find(name);
        if (it != Params.end()) return &it->second;

        // Fall through to the template's declared default (pure data, no GPU work).
        if (auto tmpl = GetTemplate())
            return tmpl->ResolveDefault(name);
        return nullptr;
    }

    void Material::ReloadFrom(const Ref<Asset>& fresh) {
        auto other = std::dynamic_pointer_cast<Material>(fresh);
        if (!other) return;
        TemplateHandle = other->TemplateHandle;
        TemplateSource = other->TemplateSource;
        Params         = other->Params;
        Textures       = other->Textures;
        Transparent    = other->Transparent;
        if (RendererName != other->RendererName) ForeignLogged = false;
        RendererName   = other->RendererName;
        m_Template     = nullptr;   // re-resolved lazily against the new data
        m_FailedEpoch  = UINT64_MAX;
        ++Version;                  // force the renderer's per-instance cache to re-pack
    }

} // namespace Echelon
