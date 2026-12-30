#pragma once

/**
 * @file AssetManager.hpp
 * @brief Central asset registry, loader, cache, and GPU-lifecycle owner (singleton).
 *
 * Responsibilities:
 *  - Resolve a source (built-in name or file path) to a stable UUID handle.
 *  - Load an asset on demand, auto-selecting an importer by file extension.
 *  - Cache loaded assets (UUID -> Ref<Asset>).
 *  - Own the GPU lifecycle: upload on load and rebuild on file hot-reload — all driven
 *    through Asset's polymorphic virtuals so the manager never names a concrete type.
 *
 * Extension points (engine or user code):
 *  - RegisterImporter(...)  — add a loader back-end for new file extensions.
 *  - RegisterPrimitive(...) — add a procedural built-in shape.
 *  A new asset type (e.g. Texture) needs only a new Asset subclass + importer +
 *  one RegisterImporter call — no changes to this class.
 */

#include "Core/Base.hpp"
#include "Core/UUID.hpp"
#include "Asset/Asset.hpp"
#include "Asset/Registry.hpp"
#include "Asset/Importers/ImportResult.hpp"

#ifndef ECHELON_DIST
#include "Platform/FileWatcher.hpp"
#endif

#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>

namespace Echelon {

    class AssetImporter; // fwd
    class Mesh;          // fwd
    class Device;        // fwd
    class Material;      // fwd

    class AssetManager {
    public:
        /** @brief Access the singleton instance. */
        static AssetManager& Get();

        // ---- Engine-internal lifecycle (called by Application) ----

        /** @brief Register engine importers + built-in primitives. */
        void Init();

        /** @brief Release cached assets' GPU resources. Call before renderer shutdown. */
        void Shutdown();

        /**
         * @brief Hot-reload changed assets (not in Dist builds), and retry the ones that failed to
         *        load once a file they need has changed. Call once per frame.
         */
        void Update();

        /**
         * @brief Seed the registry from `.meta` sidecars found under a directory.
         *
         * A handle persisted in a scene (MeshComponent::MeshHandle, etc.) is only
         * resolvable once its metadata is known. Path-based imports register it
         * lazily, but a scene loaded straight from its handle would otherwise fail.
         * Scanning the project's asset tree on open makes every persisted handle
         * resolvable up front. Recursive; type-agnostic; safe to call repeatedly.
         *
         * When several files carry the same handle (an asset copied with its `.meta`), the
         * oldest `.meta` keeps it, then the shorter path, then alphabetical order.
         */
        void RefreshRegistry(const fs::path& directory);

        // ---- Extension points ----

        /** @brief Register a loader back-end (keyed by the extensions it reports). */
        void RegisterImporter(const Ref<AssetImporter>& importer);

        /** @brief Register a procedural built-in asset generator; returns its stable handle.
         *  @param type The asset kind produced, so it is discoverable via GetAssetsByType. */
        UUID RegisterPrimitive(const std::string& name, AssetType type, std::function<Ref<Asset>()> generator);

        // ---- Resolution / loading ----

        /**
         * @brief Resolve a source string to a handle.
         * @param source A built-in primitive name (e.g. "Cube"), "shader:<name>", the bare name of a
         *               material template in the renderer's Shaders/, or a
         *               path relative to the active project's Assets directory (or absolute).
         *               Files must pass ResolveAssetFile().
         * @return A handle, or UUID::Null() if it cannot be resolved (logged if @p logMissing).
         */
        UUID GetHandle(const std::string& source, bool logMissing = true);

        /**
         * @brief A new copy of the selected renderer's default material
         *        (Templates/DefaultMaterial.ehmaterial), marked as that renderer's.
         *        Null if there is no renderer or it ships no default. "DefaultMaterial" names one.
         */
        static Ref<Material> LoadDefaultMaterial();

        /**
         * @brief Get (loading + GPU-uploading on first use) the asset for a handle.
         * @return The cached asset, or nullptr on failure (never throws). A file that fails is logged
         *         and not tried again until the epoch or a file it needs changes (see Update()).
         */
        Ref<Asset> GetAsset(const UUID& handle, bool forceReload = false);

        template<class T>
        Ref<T> GetAssetAs(const UUID& handle, bool forceReload = false) {
            return std::dynamic_pointer_cast<T>(GetAsset(handle, forceReload));
        }

        /** @brief The file of an asset; empty for built-ins and unknown handles. */
        fs::path GetFilePath(const UUID& handle) const;

        Ref<Mesh> GetMesh(const UUID& handle);
        Ref<Mesh> GetMesh(const std::string& source);

        /** @brief Re-import a file asset in place (hot-reload); bumps the epoch. */
        bool ReloadAsset(const UUID& handle);

        /**
         * @brief While one is alive, a file without a .meta gets none: for looking at an asset without
         *        using it. The next GetHandle() after that writes it, so a saved handle stays valid.
         */
        class LookOnly {
        public:
            LookOnly()  { ++Get().m_LookOnly; }
            ~LookOnly() { --Get().m_LookOnly; }
            LookOnly(const LookOnly&) = delete;
            LookOnly& operator=(const LookOnly&) = delete;
        };

        /** @brief Unload the textures that were loaded while a LookOnly was alive, so they don't count
         *         against the project's texture memory. Anything that needs one later loads it again. */
        void ReleaseLookedAt();

        // ---- GPU device ----

        /** @brief Upload the assets that were loaded before @p device existed. */
        void UploadLoaded(Device& device);

        // ---- Introspection ----

        /** @brief Monotonic counter bumped on every hot-reload. */
        uint64_t GetEpoch() const { return m_Epoch; }

        std::vector<UUID> GetAssetsByType(AssetType type) const;

    private:
        AssetManager() = default;
        ~AssetManager() = default;
        AssetManager(const AssetManager&) = delete;
        AssetManager& operator=(const AssetManager&) = delete;

        /**
         * @brief Canonical path of a file that may be loaded as an asset, or empty.
         *
         * Scenes and materials may come from someone else, so a path must name a regular file
         * with a known importer that, after resolving ".." and symlinks, is inside the project's
         * Assets/ or the selected renderer's Shaders/. Scenes follow Project::IsScenePathAllowed().
         */
        fs::path ResolveAssetFile(const fs::path& path) const;

        /** @brief True if another existing asset (or a built-in) already owns this handle. */
        bool IsHandleTaken(const UUID& handle, const fs::path& path) const;

        /** @brief Ensure a file asset is known (create/read its .meta); returns its handle.
         *  @param path A path returned by ResolveAssetFile(). */
        UUID ImportAsset(const fs::path& path);

        /** @brief Run the extension-matched importer for a file asset. Files it under m_Failed until Upload(). */
        Ref<Asset> LoadFromFile(const AssetMetadata& meta);

        /** @brief Upload a loaded file asset if there is a device; it only counts as failed if it is a shader that does not link. */
        void Upload(const UUID& handle, Asset& asset);

        AssetRegistry                        m_Registry;
        std::unordered_map<UUID, Ref<Asset>> m_Loaded;
        std::unordered_map<std::string, Ref<AssetImporter>> m_ImportersByExt;

        std::unordered_map<std::string, UUID>                  m_PrimitiveHandles;    // name -> handle
        std::unordered_map<UUID, std::function<Ref<Asset>()>>  m_PrimitiveGenerators; // handle -> generator

        /** @brief A load that failed: nothing to gain from trying again until one of these changes. */
        struct FailedLoad {
            uint64_t               Epoch = 0;
            std::vector<FileStamp> Files;   // the asset's own, and what its importer read or looked for
        };
        std::unordered_map<UUID, FailedLoad> m_Failed;
        size_t                               m_NextFailed = 0;   // the one Update() looks at next

        std::unordered_set<UUID> m_NullLogged;          // unknown handles, and built-ins that can't be created, already reported
        uint64_t                 m_DefaultFailedEpoch = UINT64_MAX;  // epoch of a failed DefaultMaterial
        uint64_t m_Epoch = 0;

        int                      m_LookOnly = 0;   ///< LookOnly objects alive
        std::unordered_set<UUID> m_WithoutMeta;    ///< assets whose .meta one of them held back
        std::vector<UUID>        m_LookedAt;       ///< textures loaded meanwhile

#ifndef ECHELON_DIST
        FileWatcher m_Watcher;
#endif
    };

} // namespace Echelon
