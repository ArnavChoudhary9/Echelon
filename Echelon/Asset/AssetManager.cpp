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
#include "Asset/Importers/Script/ScriptImporter.hpp"
#include "Asset/Importers/Input/InputImporter.hpp"
#include "Asset/Mesh/Mesh.hpp"
#include "Asset/Mesh/Primitives.hpp"
#include "Asset/Material/Material.hpp"
#include "Asset/Material/MaterialTemplate.hpp"

#include "GraphicsAPI/Device.hpp"
#include "GraphicsAPI/GraphicsAPI.hpp"
#include "Renderer/RendererService.hpp"   // the selected renderer's shader folder
#include "Project/Project.hpp"
#include "Core/FileUtils.hpp"
#include "Core/Log.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <iterator>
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

    /** @brief Handle of a file the selected renderer ships, or null for any other file. Derived from its
     *         name, because the install folder can be read-only and so can't hold a .meta. */
    static UUID ShippedHandle(const fs::path& path) {
        std::error_code ec;
        const fs::path shaders = fs::canonical(Renderer::Get().GetFile("Shaders"), ec);
        if (!IsInside(path, shaders)) return UUID::Null();
        return UUID::FromName("renderer:" + Renderer::Get().GetName() + "/" +
                              path.lexically_relative(shaders).generic_string());
    }

    Ref<Material> AssetManager::LoadDefaultMaterial() {
        const fs::path file = Renderer::Get().GetFile("Templates/DefaultMaterial.ehmaterial");
        std::error_code ec;
        if (!fs::exists(file, ec)) return nullptr;
        auto material = MaterialImporter().Import(ImportContext(file)).GetAs<Material>();
        if (material) material->RendererName = Renderer::Get().GetName();
        return material;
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
        RegisterImporter(CreateRef<ScriptImporter>());
        RegisterImporter(CreateRef<InputImporter>());

        // Procedural built-in shapes ("internal shape repository").
        RegisterPrimitive("Cube",   AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreateCube(); });
        RegisterPrimitive("Plane",  AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreatePlane(); });
        RegisterPrimitive("Sphere", AssetType::Mesh, []() -> Ref<Asset> { return MeshPrimitives::CreateSphere(); });

        // Referenced by name from scenes; the selected renderer says what it looks like.
        RegisterPrimitive("DefaultMaterial", AssetType::Material, [this]() -> Ref<Asset> {
            // Every entity that names it asks again, and a broken file would be read and reported each time.
            // So once per epoch: a repaired file is picked up after any reload.
            if (m_DefaultFailedEpoch == m_Epoch) return nullptr;
            auto material = LoadDefaultMaterial();
            if (material) return material;
            m_DefaultFailedEpoch = m_Epoch;
            ECHELON_LOG_ERROR("[Asset] Renderer '{}' has no usable default material (Templates/DefaultMaterial.ehmaterial{}).",
                                  Renderer::Get().GetName(),
                                  Renderer::Get().GetFile("").empty() ? ", it is not installed"
                                      : " in " + Renderer::Get().GetFile("").string());
            return nullptr;
        });

#ifndef ECHELON_DIST
        m_Watcher.Start();
#endif

        ECHELON_LOG_INFO("[Asset] AssetManager initialized ({} extension handlers).",
                         m_ImportersByExt.size());
    }

    void AssetManager::Shutdown() {
        // Release GPU handles while the GL context is still alive.
        for (auto& [handle, asset] : m_Loaded) {
            if (asset) asset->ReleaseGPU();
        }
        m_Loaded.clear();
        m_Failed.clear();

#ifndef ECHELON_DIST
        m_Watcher.Stop();
#endif
    }

    void AssetManager::Update() {
#ifndef ECHELON_DIST
        for (const auto& path : m_Watcher.Poll()) {
            UUID handle = m_Registry.GetHandleFromPath(path.string());
            if (!handle.IsNull())
                ReloadAsset(handle);
        }
#endif

        // A broken shader may only need a file it imports, which is no asset, or does not exist yet.
        // One failed asset per frame, because this asks the file system about each of its files.
        if (m_Failed.empty()) return;
        const auto& [handle, failed] = *std::next(m_Failed.begin(), m_NextFailed++ % m_Failed.size());
        if (std::none_of(failed.Files.begin(), failed.Files.end(),
                         [](const FileStamp& file) { return FileStamp::Of(file.Path) != file; }))
            return;
        const UUID changed = handle;   // both calls below change m_Failed
        const AssetMetadata* meta = m_Registry.GetMetadata(changed);
        if (meta && meta->WatchForChanges) ReloadAsset(changed);
        else                               m_Failed.erase(changed);   // scenes: tried when asked for
    }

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
    UUID AssetManager::GetHandle(const std::string& source, bool logMissing) {
        if (source.empty()) return UUID::Null();

        // 1) Built-in primitive by name?
        auto pit = m_PrimitiveHandles.find(source);
        if (pit != m_PrimitiveHandles.end())
            return pit->second;

        // 2) "shader:" prefix → renderer shader, resolved against the renderer's Shaders/ folder.
        //    Use this in material files to reference renderer-owned shaders without
        //    coupling them to the project's Assets directory.
        // 3) File path (relative → anchored to the project's Assets dir; absolute → as-is).
        constexpr std::string_view kShaderPrefix = "shader:";
        fs::path path(source);
        if (source.compare(0, kShaderPrefix.size(), kShaderPrefix) == 0) {
            path = Renderer::Get().GetFile(fs::path("Shaders") / source.substr(kShaderPrefix.size()));
        } else if (!path.is_absolute()) {
            // A bare template name means the renderer's own, if it has one by that name.
            const fs::path shipped = Renderer::Get().GetFile(fs::path("Shaders") / path);
            std::error_code ec;
            if (path == path.filename() && ToLower(path.extension().string()) == ".ehmaterialtype"
                && fs::exists(shipped, ec))
                path = shipped;
            else if (auto project = Project::GetActive())
                path = project->GetAssetsDirectory() / path;
        }

        const fs::path file = ResolveAssetFile(path);
        if (file.empty()) {
            if (logMissing)
                ECHELON_LOG_ERROR("[Asset] Source not found, or not an asset file inside the project's Assets folder: "
                                  "'{}' (resolved: {})", source, path.string());
            return UUID::Null();
        }
        return ImportAsset(file);
    }

    void AssetManager::ReleaseLookedAt() {
        for (const UUID& handle : m_LookedAt) {
            const auto it = m_Loaded.find(handle);
            if (it != m_Loaded.end() && it->second.use_count() == 1) m_Loaded.erase(it);
        }
        m_LookedAt.clear();
    }

    fs::path AssetManager::GetFilePath(const UUID& handle) const {
        const AssetMetadata* meta = m_Registry.GetMetadata(handle);
        return meta ? meta->FilePath : fs::path{};
    }

    fs::path AssetManager::ResolveAssetFile(const fs::path& path) const {
        const std::string ext = ToLower(path.extension().string());
        if (m_ImportersByExt.find(ext) == m_ImportersByExt.end()) return {};

        std::error_code ec;
        const fs::path shaders = fs::canonical(Renderer::Get().GetFile("Shaders"), ec);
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
        if (owner->IsMemoryOnly || ShippedHandle(owner->FilePath) == handle) return true;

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
        const fs::path metaPath = MetaPathFor(path);
        if (!existing.IsNull()) {
            if (m_LookOnly == 0 && m_WithoutMeta.erase(existing)) SaveMeta(*m_Registry.GetMetadata(existing), metaPath);
            return existing;
        }

        std::error_code ec;
        AssetMetadata meta;
        const UUID shipped = ShippedHandle(path);
        const auto loaded = shipped.IsNull() ? LoadMeta(metaPath) : std::nullopt;
        const bool isCopy = loaded && IsHandleTaken(loaded->Handle, path);
        if (!shipped.IsNull()) {
            meta.Handle = shipped;
        } else if (loaded && !isCopy) {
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
        m_Failed.erase(meta.Handle);   // it may have failed at another path

#ifndef ECHELON_DIST
        if (!meta.IsMemoryOnly && meta.WatchForChanges)
            m_Watcher.Watch(path);
#endif

        // Persist a new handle so it is stable across runs. Never write through a symlink.
        const fs::file_type metaType = fs::symlink_status(metaPath, ec).type();
        const auto project = Project::GetActive();
        const bool outside = project && !project->UnconfirmedTarget(metaPath).empty();
        if (shipped.IsNull() && !outside && (!loaded || isCopy) && (metaType == fs::file_type::not_found || metaType == fs::file_type::regular)) {
            if (m_LookOnly == 0) SaveMeta(meta, metaPath);
            else                 m_WithoutMeta.insert(meta.Handle);
        }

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

        const FileStamp own = FileStamp::Of(meta.FilePath);
        ImportContext ctx(meta.FilePath);
        ImportResult  result;
        try {
            result = it->second->Import(ctx);
        } catch (const std::exception& e) {   // e.g. bad_alloc on a huge or damaged file
            result = ImportResult(std::string("Exception: ") + e.what());
        } catch (...) {
            result = ImportResult(std::string("Unknown exception"));
        }
        FailedLoad attempt{ m_Epoch, result.GetInputs() };
        attempt.Files.push_back(own);
        m_Failed[meta.Handle] = std::move(attempt);
        if (!result.IsSuccess() || !result.GetAsset()) {
            ECHELON_LOG_ERROR("[Asset] Import failed for '{}': {}", meta.FilePath.string(), result.GetMessage());
            return nullptr;
        }
        return result.GetAsset();
    }

    void AssetManager::Upload(const UUID& handle, Asset& asset) {
        // Before the device exists, UploadLoaded() does this later.
        if (const auto device = GraphicsAPI::GetDevice())
            asset.UploadGPU(*device);
        if (asset.GetType() != AssetType::Shader || asset.IsValid())
            m_Failed.erase(handle);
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
                if (m_NullLogged.insert(handle).second)
                    ECHELON_LOG_ERROR("[Asset] Primitive generator returned null ({}).", handle.ToString());
                return nullptr;
            }
        } else {
            const AssetMetadata* meta = m_Registry.GetMetadata(handle);
            if (!meta) {
                if (m_NullLogged.insert(handle).second)
                    ECHELON_LOG_ERROR("[Asset] Unknown asset handle: {}", handle.ToString());
                return nullptr;
            }
            const auto failed = m_Failed.find(handle);
            if (!forceReload && failed != m_Failed.end() && failed->second.Epoch == m_Epoch)
                return nullptr;
            asset = LoadFromFile(*meta);
            if (!asset) return nullptr; // already logged
        }

        asset->Handle = handle;
        Upload(handle, *asset);
        m_Loaded[handle] = asset;
        if (m_LookOnly > 0 && asset->GetType() == AssetType::Texture) m_LookedAt.push_back(handle);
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

        const auto device = GraphicsAPI::GetDevice();

        // A shader can compile and still fail to link: try it before it replaces the working one.
        if (device && fresh->GetType() == AssetType::Shader) {
            fresh->UploadGPU(*device);
            if (!fresh->IsValid()) return false;   // stays in m_Failed
        }

        auto it = m_Loaded.find(handle);
        if (it != m_Loaded.end()) {
            if (const auto material = std::dynamic_pointer_cast<Material>(it->second); material && material->Unsaved) {
                if (std::static_pointer_cast<Material>(fresh)->OnDisk != material->OnDisk)
                    ECHELON_LOG_WARN("[Asset] {} changed on disk; your unsaved edits are kept. "
                                     "Saving backs that version up first.", meta->FilePath.string());
                return false;
            }
        }
        if (it != m_Loaded.end() && it->second) {
            // Update in place so any held Ref stays valid.
            it->second->ReloadFrom(fresh);
            Upload(handle, *it->second);
        } else {
            fresh->Handle = handle;
            Upload(handle, *fresh);
            m_Loaded[handle] = fresh;
        }

        std::error_code ec;
        meta->LastWriteTime = fs::last_write_time(meta->FilePath, ec);

        ++m_Epoch;
        ECHELON_LOG_INFO("[Asset] Hot-reloaded: {}", meta->FilePath.string());
        return true;
    }

    // ------------------------------------------------------------------
    // GPU device
    // ------------------------------------------------------------------
    void AssetManager::UploadLoaded(Device& device) {
        for (auto& [handle, asset] : m_Loaded) {
            if (!asset) continue;
            asset->UploadGPU(device);
            if (asset->IsValid()) m_Failed.erase(handle);
        }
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
