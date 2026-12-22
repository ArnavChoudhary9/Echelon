#include "Asset/AssetManager.hpp"

#include "Asset/AssetMetadata.hpp"
#include "Asset/Importers/Importer.hpp"
#include "Asset/Importers/ImportContext.hpp"
#include "Asset/Importers/ImportResult.hpp"
#include "Asset/Importers/OBJ/OBJImporter.hpp"
#include "Asset/Importers/Scene/SceneImporter.hpp"
#include "Asset/Importers/Shader/ShaderImporter.hpp"
#include "Asset/Importers/Material/MaterialImporter.hpp"
#include "Asset/Importers/Material/MaterialTemplateImporter.hpp"
#include "Asset/Importers/Texture/TextureImporter.hpp"
#include "Asset/Importers/RenderPipeline/RenderPipelineImporter.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Asset/Mesh/Primitives.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"

#include "Renderer/RendererService.hpp"
#include "Renderer/RendererLoader.hpp"   // ExecutableDir() for the built-in shader path
#include "Project/Project.hpp"
#include "Core/Log.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <tuple>

namespace Echelon {

    // ------------------------------------------------------------------
    // Helpers
    // ------------------------------------------------------------------
    static std::string ToLower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    static fs::path MetaPathFor(fs::path assetPath) {
        assetPath += ".meta";
        return assetPath;
    }

    /** @brief Component-wise containment test; both paths must be canonical. */
    static bool IsInside(const fs::path& path, const fs::path& directory) {
        if (directory.empty()) return false;
        return std::mismatch(directory.begin(), directory.end(), path.begin(), path.end()).first == directory.end();
    }

    // Built-in PBR template (the standard BRDF). Loaded from the `.ehmaterialtype` file
    // shipped beside the executable so the file is the single source of truth; the code
    // fallback below only runs if that file is missing (keeps the engine self-sufficient).
    static Ref<MaterialTemplate> BuildPbrTemplateFallback() {
        auto t = CreateRef<MaterialTemplate>();
        t->ShaderSource = "shader:PBR.slang";
        auto add = [&](const char* name, MaterialParam def, ParamUi ui = ParamUi::Auto) {
            MaterialTemplate::ParamDesc pd; pd.Name = name; pd.Type = def.Type; pd.Default = def; pd.Hint = ui;
            t->Params.push_back(std::move(pd));
        };
        add("BaseColor",        MaterialParam::Make(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f)), ParamUi::Color);
        add("Emissive",         MaterialParam::Make(glm::vec4(0.0f)),                   ParamUi::Color);
        add("Metallic",         MaterialParam::Make(0.0f));
        add("Roughness",        MaterialParam::Make(0.5f));
        add("Occlusion",        MaterialParam::Make(1.0f));
        add("NormalScale",      MaterialParam::Make(1.0f));
        add("UseAlbedoMap",     MaterialParam::Make(0.0f));
        add("UseNormalMap",     MaterialParam::Make(0.0f));
        add("UseMetalRoughMap", MaterialParam::Make(0.0f));
        add("UseEmissiveMap",   MaterialParam::Make(0.0f));
        for (const char* slot : { "u_Albedo", "u_Normal", "u_MetalRough", "u_Emissive" })
            t->Textures.push_back({ slot, "" });
        return t;
    }

    static Ref<MaterialTemplate> LoadOrBuildPbrTemplate() {
        std::error_code ec;
        fs::path p = RendererLoader::ExecutableDir() / "Shaders" / "PBR.ehmaterialtype";
        if (fs::exists(p, ec)) {
            MaterialTemplateImporter imp;
            auto res = imp.Import(ImportContext(p));
            if (res.IsSuccess())
                if (auto t = res.GetAs<MaterialTemplate>()) return t;
        }
        ECHELON_LOG_WARN("[Asset] Built-in PBR.ehmaterialtype not found beside the executable — using code fallback.");
        return BuildPbrTemplateFallback();
    }

    AssetManager& AssetManager::Get() {
        static AssetManager s_Instance;
        return s_Instance;
    }

    // ------------------------------------------------------------------
    // Lifecycle
    // ------------------------------------------------------------------
    void AssetManager::Init() {
        // Engine loader back-ends.
        RegisterImporter(CreateRef<OBJImporter>());
        RegisterImporter(CreateRef<SceneImporter>());
        RegisterImporter(CreateRef<ShaderImporter>());
        RegisterImporter(CreateRef<MaterialTemplateImporter>());
        RegisterImporter(CreateRef<MaterialImporter>());
        RegisterImporter(CreateRef<TextureImporter>());
        RegisterImporter(CreateRef<RenderPipelineImporter>());

        // Procedural built-in shapes ("internal shape repository").
        RegisterPrimitive("Cube",   AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreateCube(); });
        RegisterPrimitive("Plane",  AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreatePlane(); });
        RegisterPrimitive("Sphere", AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreateSphere(); });

        // Built-in PBR material template (the standard BRDF). Referenced by name
        // ("PBR.ehmaterialtype"); GetHandle() matches the primitive name before any file,
        // so both built-in and project materials resolve to this single template. Loaded
        // lazily from the shipped file (source of truth) with a code fallback.
        RegisterPrimitive("PBR.ehmaterialtype", AssetType::MaterialTemplate, []() -> Ref<Asset> { return LoadOrBuildPbrTemplate(); });

        // Built-in default material — a PBR instance used as the fallback look. PBR requires
        // its params set (unset members zero-fill → black/occluded), so seed sane ones.
        RegisterPrimitive("DefaultMaterial", AssetType::Material, []() -> Ref<Asset> {
            auto mat = CreateRef<Material>();
            mat->TemplateSource = "PBR.ehmaterialtype";
            mat->Params["BaseColor"] = MaterialParam::Make(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f));
            mat->Params["Metallic"]  = MaterialParam::Make(0.0f);
            mat->Params["Roughness"] = MaterialParam::Make(0.6f);
            mat->Params["Occlusion"] = MaterialParam::Make(1.0f);
            return mat;
        });

        // Rebuild GPU resources whenever the active renderer (back-end) changes.
        m_RendererListener = Renderer::Get().AddChangeListener(
            [this](RendererAPI* r) { OnRendererChanged(r); });

#ifndef ECHELON_DIST
        m_Watcher.Start();
#endif

        ECHELON_LOG_INFO("[Asset] AssetManager initialized ({} extension handlers).",
                         m_ImportersByExt.size());
    }

    void AssetManager::Shutdown() {
        if (m_RendererListener) {
            Renderer::Get().RemoveChangeListener(m_RendererListener);
            m_RendererListener = 0;
        }
        // Release GPU handles while the GL context is still alive.
        for (auto& [handle, asset] : m_Loaded) {
            if (asset) asset->ReleaseGPU();
        }
        m_Loaded.clear();

#ifndef ECHELON_DIST
        m_Watcher.Stop();
#endif
    }

#ifndef ECHELON_DIST
    void AssetManager::Update() {
        for (const auto& path : m_Watcher.Poll()) {
            UUID handle = m_Registry.GetHandleFromPath(path.string());
            if (!handle.IsNull())
                ReloadAsset(handle);
        }
    }
#endif

    void AssetManager::RefreshRegistry(const fs::path& directory) {
        std::error_code ec;
        if (!fs::exists(directory, ec)) return;

        // Sorted, because directory order is arbitrary and the first file registered keeps a shared handle.
        std::vector<std::tuple<fs::file_time_type, size_t, fs::path>> found;
        for (fs::recursive_directory_iterator it(directory, ec), end; it != end; it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;

            const fs::path& metaPath = it->path();
            if (ToLower(metaPath.extension().string()) != ".meta") continue;

            // The asset lives beside its sidecar: "<asset>.meta" -> "<asset>".
            fs::path assetPath = metaPath;
            assetPath.replace_extension();
            assetPath = ResolveAssetFile(assetPath);
            if (assetPath.empty()) continue;

            // ImportAsset dedups by path, but skip the extra work when known.
            if (!m_Registry.GetHandleFromPath(assetPath.string()).IsNull()) continue;

            found.emplace_back(fs::last_write_time(metaPath, ec), assetPath.string().size(), assetPath);
        }
        std::sort(found.begin(), found.end());

        size_t count = 0;
        for (const auto& [time, length, assetPath] : found)
            if (!ImportAsset(assetPath).IsNull())
                ++count;

        if (count > 0)
            ECHELON_LOG_INFO("[Asset] Registered {} asset(s) from '{}'.", count, directory.string());
    }

    // ------------------------------------------------------------------
    // Extension points
    // ------------------------------------------------------------------
    void AssetManager::RegisterImporter(const Ref<AssetImporter>& importer) {
        if (!importer) return;
        for (const auto& ext : importer->GetSupportedExtensions())
            m_ImportersByExt[ToLower(ext)] = importer;
    }

    UUID AssetManager::RegisterPrimitive(const std::string& name, AssetType type, std::function<Ref<Asset>()> generator) {
        UUID handle = UUID::FromName("builtin:" + name);
        m_PrimitiveHandles[name]      = handle;
        m_PrimitiveGenerators[handle] = std::move(generator);

        AssetMetadata meta;
        meta.Handle          = handle;
        meta.Type            = type;
        meta.IsMemoryOnly    = true;
        meta.WatchForChanges = false;
        m_Registry.SetMetadata(meta);

        return handle;
    }

    // ------------------------------------------------------------------
    // Resolution
    // ------------------------------------------------------------------
    UUID AssetManager::GetHandle(const std::string& source) {
        if (source.empty()) return UUID::Null();

        // 1) Built-in primitive by name?
        auto pit = m_PrimitiveHandles.find(source);
        if (pit != m_PrimitiveHandles.end())
            return pit->second;

        // 2) "shader:" prefix → renderer shader, resolved against <exe>/Shaders/.
        //    Use this in material files to reference renderer-owned shaders without
        //    coupling them to the project's Assets directory.
        // 3) File path (relative → anchored to the project's Assets dir; absolute → as-is).
        constexpr std::string_view kShaderPrefix = "shader:";
        fs::path path(source);
        if (source.compare(0, kShaderPrefix.size(), kShaderPrefix) == 0) {
            path = RendererLoader::ExecutableDir() / "Shaders" / source.substr(kShaderPrefix.size());
        } else if (!path.is_absolute()) {
            if (auto project = Project::GetActive())
                path = project->GetAssetsDirectory() / path;
        }

        const fs::path file = ResolveAssetFile(path);
        if (file.empty()) {
            ECHELON_LOG_ERROR("[Asset] Source not found, or not an asset file inside the project's Assets folder: "
                              "'{}' (resolved: {})", source, path.string());
            return UUID::Null();
        }
        return ImportAsset(file);
    }

    fs::path AssetManager::ResolveAssetFile(const fs::path& path) const {
        const std::string ext = ToLower(path.extension().string());
        if (m_ImportersByExt.find(ext) == m_ImportersByExt.end()) return {};

        std::error_code ec;
        const fs::path shaders = fs::canonical(RendererLoader::ExecutableDir() / "Shaders", ec);
        fs::path root, assets;
        const auto project = Project::GetActive();
        if (project) {
            root   = fs::canonical(fs::current_path(ec) / project->GetRootDirectory(), ec);
            assets = fs::canonical(project->GetAssetsDirectory(), ec);
        }

        // Windows "\\host\share": even checking that the file exists would contact that host.
        const fs::path rootName = path.root_name();
        if (rootName.string().size() > 2 && rootName != root.root_name() && rootName != shaders.root_name())
            return {};

        const fs::path file = fs::canonical(path, ec);
        if (ec || !fs::is_regular_file(file, ec)) return {};

        // A symlink may point at another kind of file, so judge the resolved name.
        const auto importer = m_ImportersByExt.find(ToLower(file.extension().string()));
        if (importer == m_ImportersByExt.end()) return {};

        const bool isScene = importer->second->GetAssetType() == AssetType::Scene;
        const bool allowed = IsInside(file, shaders)
                          || (IsInside(file, assets) && IsInside(assets, root))
                          || (isScene && project && project->IsScenePathAllowed(path));
        return allowed ? file : fs::path{};
    }

    bool AssetManager::IsHandleTaken(const UUID& handle, const fs::path& path) const {
        const AssetMetadata* owner = m_Registry.GetMetadata(handle);
        if (!owner || owner->FilePath == path) return false;
        if (owner->IsMemoryOnly) return true;

        // Gone, or its .meta went elsewhere: the asset was moved, so the handle moves with it.
        // Not ResolveAssetFile(): it refuses the real path of a scene reached through a link.
        std::error_code ec;
        if (fs::canonical(owner->FilePath, ec) != owner->FilePath) return false;
        const auto ownerMeta = LoadMeta(MetaPathFor(owner->FilePath));
        return ownerMeta && ownerMeta->Handle == handle;
    }

    UUID AssetManager::ImportAsset(const fs::path& path) {
        const std::string key = path.string();

        // Already registered for this path?
        UUID existing = m_Registry.GetHandleFromPath(key);
        if (!existing.IsNull())
            return existing;

        const fs::path metaPath = MetaPathFor(path);

        std::error_code ec;
        AssetMetadata meta;
        const auto loaded = LoadMeta(metaPath);
        const bool isCopy = loaded && IsHandleTaken(loaded->Handle, path);
        if (loaded && !isCopy) {
            meta = *loaded;
            // The handle's previous file still exists, so what is cached is that file's content.
            const AssetMetadata* previous = m_Registry.GetMetadata(meta.Handle);
            if (previous && previous->FilePath != path && fs::exists(previous->FilePath, ec))
                m_Loaded.erase(meta.Handle);
        } else {
            meta.Handle = UUID(); // fresh random handle for a new asset
            if (isCopy)
                ECHELON_LOG_WARN("[Asset] '{}' has the same handle as another asset (copied with its .meta?); "
                                 "giving it a new one.", key);
        }

        meta.FilePath     = path;
        meta.IsMemoryOnly = false;

        // Type is authoritative from the importer that handles this extension.
        const std::string ext = ToLower(path.extension().string());
        auto iit = m_ImportersByExt.find(ext);
        if (iit != m_ImportersByExt.end())
            meta.Type = iit->second->GetAssetType();

        // Scenes are not auto-hot-reloaded (would clobber in-editor edits).
        if (meta.Type == AssetType::Scene)
            meta.WatchForChanges = false;

        meta.LastWriteTime = fs::last_write_time(path, ec);

        m_Registry.SetMetadata(meta);

#ifndef ECHELON_DIST
        if (!meta.IsMemoryOnly && meta.WatchForChanges)
            m_Watcher.Watch(path);
#endif

        // Persist a new handle so it is stable across runs. Never write through a symlink.
        const fs::file_type metaType = fs::symlink_status(metaPath, ec).type();
        if ((!loaded || isCopy) && (metaType == fs::file_type::not_found || metaType == fs::file_type::regular))
            SaveMeta(meta, metaPath);

        return meta.Handle;
    }

    // ------------------------------------------------------------------
    // Loading
    // ------------------------------------------------------------------
    Ref<Asset> AssetManager::LoadFromFile(const AssetMetadata& meta) {
        const std::string ext = ToLower(meta.FilePath.extension().string());
        auto it = m_ImportersByExt.find(ext);
        if (it == m_ImportersByExt.end()) {
            ECHELON_LOG_ERROR("[Asset] No importer for extension '{}' ({}).", ext, meta.FilePath.string());
            return nullptr;
        }

        ImportContext ctx(meta.FilePath);
        ImportResult  result;
        try {
            result = it->second->Import(ctx);
        } catch (const std::exception& e) {   // e.g. bad_alloc on a huge or damaged file
            result = ImportResult(std::string("Exception: ") + e.what());
        } catch (...) {
            result = ImportResult(std::string("Unknown exception"));
        }
        if (!result.IsSuccess() || !result.GetAsset()) {
            ECHELON_LOG_ERROR("[Asset] Import failed for '{}': {}", meta.FilePath.string(), result.GetMessage());
            return nullptr;
        }
        return result.GetAsset();
    }

    Ref<Asset> AssetManager::GetAsset(const UUID& handle, bool forceReload) {
        if (handle.IsNull()) return nullptr;

        if (!forceReload) {
            auto it = m_Loaded.find(handle);
            if (it != m_Loaded.end())
                return it->second;
        }

        Ref<Asset> asset;

        // Procedural primitive?
        auto git = m_PrimitiveGenerators.find(handle);
        if (git != m_PrimitiveGenerators.end()) {
            asset = git->second ? git->second() : nullptr;
            if (!asset) {
                ECHELON_LOG_ERROR("[Asset] Primitive generator returned null ({}).", handle.ToString());
                return nullptr;
            }
        } else {
            const AssetMetadata* meta = m_Registry.GetMetadata(handle);
            if (!meta) {
                ECHELON_LOG_ERROR("[Asset] Unknown asset handle: {}", handle.ToString());
                return nullptr;
            }
            asset = LoadFromFile(*meta);
            if (!asset) return nullptr; // already logged
        }

        asset->Handle = handle;

        // Realize GPU resources against the active renderer, if any.
        if (auto* renderer = Renderer::Get().GetActive())
            asset->UploadGPU(renderer);

        m_Loaded[handle] = asset;
        return asset;
    }

    Ref<Mesh> AssetManager::GetMesh(const UUID& handle) {
        return std::dynamic_pointer_cast<Mesh>(GetAsset(handle));
    }

    Ref<Mesh> AssetManager::GetMesh(const std::string& source) {
        return GetMesh(GetHandle(source));
    }

    bool AssetManager::ReloadAsset(const UUID& handle) {
        AssetMetadata* meta = m_Registry.GetMetadata(handle);
        if (!meta || meta->IsMemoryOnly) return false;

        Ref<Asset> fresh = LoadFromFile(*meta);
        if (!fresh) return false; // keep the previous asset on failure

        // A shader can compile and still fail to link: try it before it replaces the working one.
        if (auto* renderer = Renderer::Get().GetActive();
            renderer && renderer->GetDevice() && fresh->GetType() == AssetType::Shader) {
            fresh->UploadGPU(renderer);
            if (!fresh->IsValid()) return false;
        }

        auto it = m_Loaded.find(handle);
        if (it != m_Loaded.end() && it->second) {
            // Update in place so any held Ref stays valid.
            it->second->ReloadFrom(fresh);
            if (auto* renderer = Renderer::Get().GetActive())
                it->second->UploadGPU(renderer);
        } else {
            fresh->Handle = handle;
            if (auto* renderer = Renderer::Get().GetActive())
                fresh->UploadGPU(renderer);
            m_Loaded[handle] = fresh;
        }

        std::error_code ec;
        meta->LastWriteTime = fs::last_write_time(meta->FilePath, ec);

        ++m_Epoch;
        ECHELON_LOG_INFO("[Asset] Hot-reloaded: {}", meta->FilePath.string());
        return true;
    }

    // ------------------------------------------------------------------
    // Renderer hot-swap
    // ------------------------------------------------------------------
    void AssetManager::OnRendererChanged(RendererAPI* renderer) {
        if (!renderer) return;

        for (auto& [handle, asset] : m_Loaded) {
            if (!asset) continue;
            asset->ReleaseGPU();
            asset->UploadGPU(renderer);
        }

        ++m_Epoch;
        if (!m_Loaded.empty())
            ECHELON_LOG_INFO("[Asset] Rebuilt GPU resources for {} assets (renderer changed).",
                             m_Loaded.size());
    }

    // ------------------------------------------------------------------
    // Introspection
    // ------------------------------------------------------------------
    std::vector<UUID> AssetManager::GetAssetsByType(AssetType type) const {
        std::vector<UUID> result;
        for (const auto& [handle, meta] : m_Registry.GetAll())
            if (meta.Type == type) result.push_back(handle);
        return result;
    }

} // namespace Echelon
