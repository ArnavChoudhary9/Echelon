#pragma once

/**
 * @file MaterialPreviews.hpp
 * @brief Pictures of .ehmaterial files for the Content Browser, drawn by the running renderer.
 *
 * The file is read directly, so looking into a folder adds nothing to the AssetManager and creates
 * no .meta files (its textures and template are loaded as for any material in use).
 * They show the saved file, not unsaved edits in the Inspector.
 *
 * A drawn preview is kept as a file (PreviewFiles). While nothing it depends on changes, later runs
 * show that file and load neither the material nor its template, shader or textures.
 */

#include "ImageThumbnails.hpp"

#include "Echelon/Asset/AssetManager.hpp"
#include "Echelon/Asset/Importers/ImportContext.hpp"
#include "Echelon/Asset/Importers/ImportResult.hpp"
#include "Echelon/Asset/Importers/Material/MaterialImporter.hpp"
#include "Echelon/Asset/Material/Material.hpp"
#include "Echelon/Asset/Material/MaterialTemplate.hpp"
#include "Echelon/Asset/RenderPipeline/RenderPipelineAsset.hpp"
#include "Echelon/Asset/Shader/ShaderAsset.hpp"
#include "Echelon/GraphicsAPI/Device.hpp"
#include "Echelon/GraphicsAPI/GraphicsAPI.hpp"
#include "Echelon/Project/Project.hpp"
#include "Echelon/Renderer/RendererService.hpp"

/** @brief What a material's preview depends on besides the files its .ehmaterial leads to. */
struct PreviewSetup {
    std::string RendererName;
    fs::path    RendererFolder;
    fs::path    Pipeline;   ///< the project's; may not exist

    // shortcut: the pipeline's place is BaseRenderer's default, ask the renderer if one ever uses another.
    static PreviewSetup Current() {
        const auto& renderer = Echelon::Renderer::Get();
        const auto  project  = Echelon::Project::GetActive();
        return { renderer.GetName(), renderer.GetFile("."),
                 project ? project->GetAssetsDirectory() / "Pipelines/Forward.ehpipeline" : fs::path{} };
    }

    /** @brief The renderer's files (shaders, the plugin), without the .meta files the engine adds as it runs. */
    std::vector<fs::path> RendererFiles() const {
        std::vector<fs::path> files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(RendererFolder, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code gone;
            if (it->is_regular_file(gone) && it->path().extension() != ".meta") files.push_back(it->path());
        }
        std::sort(files.begin(), files.end());
        return files;
    }

    /** @brief One word that changes with the renderer, any of its files (shaders, the plugin) or the pipeline. */
    std::string Recipe() const {
        std::string all = RendererName + '\n' + PreviewFiles::Stamp(Pipeline);
        for (const fs::path& file : RendererFiles()) {
            std::error_code gone;
            // Relative: an AppImage is mounted somewhere else on every start.
            all += file.lexically_relative(RendererFolder).string() + ' ' + std::to_string(fs::file_size(file, gone)) + ' '
                 + std::to_string(fs::last_write_time(file, gone).time_since_epoch().count()) + '\n';
        }
        return std::to_string(PreviewFiles::Hash(all));
    }
};

/**
 * @brief The files a preview was made from, collected for PreviewFiles::Save().
 *
 * A file changed since the editor started may differ from what is loaded (e.g. a shader that did
 * not compile), so such a preview is not kept; the next start makes it once more.
 */
class PreviewSources {
public:
    explicit PreviewSources(fs::path rendererFolder) {
        std::error_code ec;
        m_RendererFolder = fs::canonical(rendererFolder, ec);
    }

    void Add(const fs::path& file) {
        std::error_code ec;
        const fs::path path = fs::canonical(file, ec);
        if (ec) { Complete = false; return; }
        const fs::path inside = path.lexically_relative(m_RendererFolder);
        const bool     ours   = !m_RendererFolder.empty() && !inside.empty() && *inside.begin() != "..";
        if (fs::last_write_time(path, ec) >= s_EditorStart) Complete = false;
        if (!ours) Stamps.push_back(PreviewFiles::Stamp(path));   // the renderer's are in the recipe
    }

    /** @brief A file that is an asset itself, which hot reload should watch. */
    void AddAsset(const fs::path& file) {
        Add(file);
        std::error_code ec;
        const fs::path shipped = fs::canonical(file, ec).lexically_relative(m_RendererFolder / "Shaders");
        const bool     ours    = !m_RendererFolder.empty() && !shipped.empty() && *shipped.begin() != "..";
        Stamps.push_back(PreviewFiles::AssetLine(ours ? "shader:" + shipped.string() : fs::absolute(file, ec).string()));
    }

    std::vector<std::string> Stamps;
    bool                     Complete = true;   ///< false: the preview must not be kept

private:
    inline static const fs::file_time_type s_EditorStart = fs::file_time_type::clock::now();
    fs::path m_RendererFolder;
};

class MaterialPreviews {
public:
    /** @brief Take the next step for one material: show the kept picture, or draw it. Call once per frame. */
    void Update() {
        m_Cache.NextFrame();
        if (!m_Lookup.valid() && !IsSaving())   // none is waiting; until then they may share textures
            Echelon::AssetManager::Get().ReleaseLookedAt();
        if (!m_Lookup.valid() || m_Lookup.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const Found found = m_Lookup.get();
        if (found.Pixels.Width) {
            m_Cache.Put(m_File, m_Stamp, UploadPreview(found.Pixels));
            // Nothing was loaded, so nothing watches these files for changes yet.
            const Echelon::AssetManager::LookOnly lookOnly;
            for (const std::string& asset : found.Assets) Echelon::AssetManager::Get().GetHandle(asset, false);
            return;
        }
        const Echelon::AssetManager::LookOnly lookOnly;   // browsing writes no .meta files
        Echelon::Ref<Echelon::Material> material;
        const auto picture = Draw(m_File, material);
        m_Cache.Put(m_File, m_Stamp, picture);   // null too: a broken file is reported once, not every frame
        if (picture) Keep(*material, *picture, found);
    }

    /** @brief The preview of a file that is on screen; null while it waits for its turn and when it can't be drawn. */
    Echelon::Ref<Echelon::Texture> Get(const fs::path& file, PreviewStamp stamp) {
        stamp.Epoch = Echelon::AssetManager::Get().GetEpoch();   // its textures, template or shader may have changed
        bool wanted = false;
        auto picture = m_Cache.Get(file, stamp, wanted);
        if (wanted && !m_Lookup.valid() && !IsSaving()) {   // busy: it is asked for again next frame
            m_File   = file;
            m_Stamp  = stamp;
            m_Lookup = std::async(std::launch::async, [file, files = m_Files, setup = PreviewSetup::Current()] {
                Found found;
                found.Recipe = setup.Recipe();
                found.Source = PreviewFiles::Stamp(file);
                found.Pixels = files.Load(file, found.Recipe, &found.Assets);
                if (found.Pixels.Width) ECHELON_LOG_DEBUG("[Preview] Loaded from the cache: '{}'", file.string());
                return found;
            });
        }
        return picture;
    }

private:
    struct Found {
        ThumbnailPixels Pixels;
        std::string     Recipe, Source;   ///< for keeping a new one: the state before it was drawn
        std::vector<std::string> Assets;
    };

    static Echelon::Ref<Echelon::Texture> Draw(const fs::path& file, Echelon::Ref<Echelon::Material>& material) {
        const auto device   = Echelon::GraphicsAPI::GetDevice();
        auto*      renderer = Echelon::Renderer::Get().GetActive();
        if (!device || !renderer) return nullptr;

        material = Echelon::MaterialImporter().Import(Echelon::ImportContext(file)).GetAs<Echelon::Material>();
        if (!material || !material->IsForSelectedRenderer()) return nullptr;

        Echelon::TextureDesc desc;
        desc.Type      = Echelon::TextureType::RenderTarget;
        desc.Format    = Echelon::TextureFormat::RGBA8_UNORM;
        desc.Usage     = Echelon::TextureUsage::RenderTarget | Echelon::TextureUsage::Storage | Echelon::TextureUsage::Sampled;
        desc.Width     = kThumbnailSide;
        desc.Height    = kThumbnailSide;
        desc.DebugName = "MaterialPreview";
        const auto picture = device->CreateTexture(desc);
        if (!picture || !renderer->RenderMaterialPreview(material, picture)) return nullptr;
        ECHELON_LOG_DEBUG("[Preview] Drawn: '{}'", file.string());
        return picture;
    }

    bool IsSaving() const {
        return m_Save.valid() && m_Save.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    }

    // Write a drawn preview to the cache folder, unless one of its files can't be named for certain.
    void Keep(const Echelon::Material& material, const Echelon::Texture& picture, const Found& found) {
        auto& assets = Echelon::AssetManager::Get();
        const PreviewSetup setup = PreviewSetup::Current();
        PreviewSources sources(setup.RendererFolder);

        const auto addShader = [&](Echelon::UUID handle) {
            const auto shader = handle.IsNull() ? nullptr : assets.GetAssetAs<Echelon::ShaderAsset>(handle);
            if (!shader) { sources.Complete = false; return; }
            sources.AddAsset(assets.GetFilePath(handle));
            for (const std::string& file : shader->SourceFiles) sources.Add(file);
        };

        const auto type = material.GetTemplate();
        if (!type) return;
        sources.AddAsset(assets.GetFilePath(type->Handle));
        const bool byHandle = !type->ShaderHandle.IsNull() && assets.GetAssetAs<Echelon::ShaderAsset>(type->ShaderHandle);
        addShader(byHandle ? type->ShaderHandle : assets.GetHandle(type->ShaderSource, false));

        for (const auto& [slot, path] : material.Textures)
            if (!path.empty()) sources.AddAsset(assets.GetFilePath(assets.GetHandle(path, false)));
        for (const auto& slot : type->Textures)
            if (!slot.DefaultPath.empty() && !material.Textures.contains(slot.Slot))
                sources.AddAsset(assets.GetFilePath(assets.GetHandle(slot.DefaultPath, false)));

        std::error_code ec;
        if (fs::exists(setup.Pipeline, ec)) {
            sources.Add(setup.Pipeline);
            const auto pipeline = assets.GetAssetAs<Echelon::RenderPipelineAsset>(assets.GetHandle(setup.Pipeline.string(), false));
            if (!pipeline) return;
            for (const auto& pass : pipeline->GetDescription().Passes)
                if (!pass.Shader.empty() && !fs::exists(setup.RendererFolder / "Shaders" / pass.Shader, ec))
                    addShader(assets.GetHandle(pass.Shader, false));
        }
        for (const fs::path& file : setup.RendererFiles()) sources.Add(file);
        if (!sources.Complete) return;

        ThumbnailPixels pixels{ picture.GetWidth(), picture.GetHeight(), {} };
        pixels.Rgba.resize(size_t(pixels.Width) * pixels.Height * 4);
        if (!picture.GetData(pixels.Rgba.data(), pixels.Rgba.size())) return;
        sources.Stamps.insert(sources.Stamps.begin(), found.Source);
        m_Save = std::async(std::launch::async,
            [pixels = std::move(pixels), stamps = std::move(sources.Stamps), file = m_File, recipe = found.Recipe, files = m_Files] {
                files.Save(pixels, file, recipe, stamps);
            });
    }

    PreviewFiles       m_Files = UserPreviewFiles();
    PreviewCache       m_Cache{ 256 };   // 100 KiB each
    std::future<Found> m_Lookup;         // the one being looked up in the cache folder
    std::future<void>  m_Save;
    fs::path           m_File;           // of m_Lookup
    PreviewStamp          m_Stamp;
};
