#pragma once

/**
 * @file MaterialPreviews.hpp
 * @brief Pictures of .ehmaterial files for the Content Browser, drawn by the running renderer.
 *
 * The file is read directly, so looking into a folder adds nothing to the AssetManager and creates
 * no .meta for the material (its textures and template are loaded as for any material in use).
 * They show the saved file, not unsaved edits in the Inspector.
 */

#include "PreviewCache.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/ImportContext.hpp"
#include "Echelon/Asset/Importers/ImportResult.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Renderer/RendererService.hpp"

class MaterialPreviews {
public:
    /** @brief Call once per frame. */
    void Update() {
        m_Cache.NextFrame();
        m_MadeOne = false;
    }

    /** @brief The preview of a file that is on screen; null while it waits for its turn and when it can't be drawn. */
    Echelon::Ref<Echelon::Texture> Get(const fs::path& file, FileStamp stamp) {
        stamp.Epoch = Echelon::AssetManager::Get().GetEpoch();   // its textures, template or shader may have changed
        bool wanted = false;
        auto picture = m_Cache.Get(file, stamp, wanted);
        if (wanted && !m_MadeOne) {
            m_MadeOne = true;
            picture   = Draw(file);
            m_Cache.Put(file, stamp, picture);   // null too: a broken file is reported once, not every frame
        }
        return picture;
    }

private:
    static constexpr uint32_t kSide = 160;   // about 1.5x the size it is shown at

    static Echelon::Ref<Echelon::Texture> Draw(const fs::path& file) {
        const auto device   = Echelon::GraphicsAPI::GetDevice();
        auto*      renderer = Echelon::Renderer::Get().GetActive();
        if (!device || !renderer) return nullptr;

        const auto material = Echelon::MaterialImporter().Import(Echelon::ImportContext(file)).GetAs<Echelon::Material>();
        if (!material || !material->IsForSelectedRenderer()) return nullptr;

        Echelon::TextureDesc desc;
        desc.Type      = Echelon::TextureType::RenderTarget;
        desc.Format    = Echelon::TextureFormat::RGBA8_UNORM;
        desc.Usage     = Echelon::TextureUsage::RenderTarget | Echelon::TextureUsage::Storage | Echelon::TextureUsage::Sampled;
        desc.Width     = kSide;
        desc.Height    = kSide;
        desc.DebugName = "MaterialPreview";
        const auto picture = device->CreateTexture(desc);
        return picture && renderer->RenderMaterialPreview(material, picture) ? picture : nullptr;
    }

    PreviewCache m_Cache{ 256 };   // 100 KiB each
    bool         m_MadeOne = false;
};
