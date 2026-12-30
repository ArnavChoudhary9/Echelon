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

    bool Material::IsForSelectedRenderer() const {
        if (RendererName == kUnreadableRenderer) return false;
        const std::string& selected = Renderer::Get().GetName();
        return selected.empty() || selected == GetOwner();   // empty: nothing was selected (no application)
    }

    Ref<MaterialTemplate> Material::GetTemplate() const {
        if (m_Template) return m_Template;

        auto& assets = AssetManager::Get();
        if (!TemplateHandle.IsNull())
            m_Template = assets.GetAssetAs<MaterialTemplate>(TemplateHandle);
        if (!m_Template && !TemplateSource.empty()) {
            // Looked up on every call, so a file created later is found; the Inspector asks
            // every frame, so a missing one is logged only once.
            UUID h = assets.GetHandle(TemplateSource, !m_MissingReported);
            m_MissingReported = h.IsNull();
            if (!h.IsNull()) m_Template = assets.GetAssetAs<MaterialTemplate>(h);
        }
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
        Unsaved        = other->Unsaved;
        OnDisk         = other->OnDisk;
        AutoEmissive   = other->AutoEmissive;
        m_Template     = nullptr;   // re-resolved lazily against the new data
        m_MissingReported = false;
        ++Version;                  // force the renderer's per-instance cache to re-pack
    }

} // namespace Echelon
