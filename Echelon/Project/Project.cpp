#include "Project.hpp"

#include "Core/FileUtils.hpp"
#include "Core/Log.hpp"
#include "Core/Version.hpp"
#include "Platform/InputActions.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"
#include "Asset/AssetManager.hpp"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

namespace Echelon {

    // ------------------------------------------------------------------
    // Static members
    // ------------------------------------------------------------------
    Ref<Project> Project::s_ActiveProject = nullptr;

    // ------------------------------------------------------------------
    // Internal helpers
    // ------------------------------------------------------------------
    void Project::DeriveSubPaths() {
        m_Config.ScenesDirectory    = m_Config.RootDirectory / "Scenes";
        m_Config.AssetsDirectory    = m_Config.RootDirectory / "Assets";
        m_Config.ResourcesDirectory = m_Config.RootDirectory / "Resources";
        m_Config.BuildsDirectory    = m_Config.RootDirectory / "Builds";
    }

    void Project::EnsureDirectories() const {
        for (const fs::path& dir : { m_Config.RootDirectory, m_Config.ScenesDirectory, m_Config.AssetsDirectory,
                                     m_Config.ResourcesDirectory, m_Config.BuildsDirectory }) {
            std::error_code ec;   // not fatal: a read-only project can still be opened
            if (dir != m_Config.RootDirectory && !UnconfirmedTarget(dir).empty()) continue;
            fs::create_directories(dir, ec);
            if (ec)
                ECHELON_LOG_ERROR("[Project] Could not create folder {}: {}", dir.string(), ec.message());
        }
    }

    fs::path Project::GetProjectFilePath() const {
        return m_ProjectFile;
    }

    /** @brief @p path absolute, without a trailing "/" or "/.", so that its last part is the folder's name. */
    static fs::path CleanProjectPath(const fs::path& requested) {
        fs::path path = fs::absolute(requested);
        std::error_code ec;
        if (std::find(path.begin(), path.end(), "..") != path.end())   // resolved on disk: the part before it may be a link
            if (const fs::path real = fs::weakly_canonical(path, ec); !ec) path = real;
        while (path.has_relative_path() && (!path.has_filename() || path.filename() == "."))
            path = path.parent_path();
        return path;
    }

    /** @brief The .ehproj files to try for @p path, a file or folder: a file the user pointed at comes first. */
    static std::vector<fs::path> ProjectFiles(const fs::path& path, const fs::path& dir) {
        std::error_code ec;
        std::vector<fs::path> files;
        if (path != dir && fs::exists(path, ec)) files.push_back(path);
        for (const auto& entry : fs::directory_iterator(dir, ec))
            if (entry.path().extension() == ".ehproj" && entry.path() != path) files.push_back(entry.path());
        return files;
    }

    /** @brief The folder of the project at @p path, which names it or its .ehproj file. */
    static fs::path ProjectFolder(const fs::path& path) {
        std::error_code ec;
        return path.extension() == ".ehproj" && !fs::is_directory(path, ec) ? path.parent_path() : path;
    }

    bool Project::IsScenePathAllowed(const fs::path& path) const {
        const auto isInside = [](const fs::path& file, const fs::path& directory) {
            const fs::path relative = file.lexically_relative(directory);
            return !relative.empty() && *relative.begin() != "..";
        };
        std::error_code ec;
        const fs::path root = fs::weakly_canonical(m_Config.RootDirectory, ec);
        if (ec) return false;
        const fs::path real = fs::weakly_canonical(FollowSymlinks(path), ec);
        if (ec) return false;
        if (isInside(real, root)) return true;

        // Only links lead outside: fine for a scene (e.g. a shared Scenes/ folder), not for other files.
        return real.extension() == ".ehscene" &&
               isInside(path.lexically_normal(), m_Config.RootDirectory.lexically_normal());
    }

    fs::path Project::ResolveScenePath(const fs::path& path) const {
        if (path.is_absolute()) return path;

        // Relative paths resolve against the Scenes directory first. Fall back
        // to the project root so legacy "Scenes/<name>" values (which would
        // otherwise double the Scenes segment) still resolve. If neither
        // exists, only a legacy value keeps the root path.
        std::error_code ec;
        const fs::path inScenes = m_Config.ScenesDirectory / path;
        const fs::path inRoot   = m_Config.RootDirectory / path;
        if (fs::exists(inScenes, ec)) return inScenes;
        const bool legacyPrefix = !path.empty() && *path.begin() == "Scenes";
        return legacyPrefix || fs::exists(inRoot, ec) ? inRoot : inScenes;
    }

    // ------------------------------------------------------------------
    // Create
    // ------------------------------------------------------------------
    Ref<Project> Project::Create(const fs::path& projectDir, const std::string& name,
                                 const fs::path& pipelineTemplate, const std::string& renderer) {
        auto project = CreateRef<Project>();

        project->m_Config.Name          = name;
        project->m_Config.Renderer      = renderer;
        project->m_Config.RootDirectory = CleanProjectPath(projectDir);
        project->m_ProjectFile          = project->m_Config.RootDirectory / (name + ".ehproj");
        project->DeriveSubPaths();
        project->EnsureDirectories();

        std::error_code ec;
        // A link can lead anything here out of the project: then nothing is written there.
        const auto inside = [&](const fs::path& file) {
            const fs::path outside = project->UnconfirmedTarget(file);
            if (!outside.empty())
                ECHELON_LOG_WARN("[Project] Not written: {} is outside the project", outside.string());
            return outside.empty();
        };

        // Create a default empty scene if one does not already exist, and adopt
        // it as the current scene so a freshly-created project is immediately
        // usable (and SaveScene() has a valid path to write to).
        auto defaultSceneRelative = std::string("Default.ehscene");
        auto defaultScenePath     = project->m_Config.ScenesDirectory / defaultSceneRelative;
        // symlink_status: a dangling link counts as existing, so nothing is written through it.
        if (!fs::exists(fs::symlink_status(defaultScenePath, ec)) && inside(defaultScenePath)) {
            auto scene = CreateRef<Scene>("Default Scene");
            SceneSerializer serializer(scene);
            if (!serializer.Serialize(defaultScenePath))
                return nullptr;   // already logged

            project->m_CurrentScene     = scene;
            project->m_CurrentScenePath = defaultScenePath;
            project->m_SceneOnDisk      = HashFile(defaultScenePath);
            ECHELON_LOG_INFO("[Project] Created default scene: {}", defaultScenePath.string());
        }

        // Seed the render pipeline from the chosen template, else (or if the copy fails)
        // the basic one below (create only: deleting it later is a valid opt-out).
        auto pipelinePath = project->m_Config.AssetsDirectory / "Pipelines" / "Forward.ehpipeline";
        const bool seed = inside(pipelinePath);
        if (seed) fs::create_directories(pipelinePath.parent_path(), ec);
        if (seed && !pipelineTemplate.empty() && !fs::exists(pipelinePath, ec)) {
            if (CopyWritable(pipelineTemplate, pipelinePath, ec))
                ECHELON_LOG_INFO("[Project] Created render pipeline from template {}: {}",
                                 pipelineTemplate.string(), pipelinePath.string());
            else
                ECHELON_LOG_ERROR("[Project] Could not copy pipeline template {} ({}); using the basic pipeline",
                                  pipelineTemplate.string(), ec.message());
        }
        if (seed && !fs::exists(pipelinePath, ec)) {
            std::ofstream(pipelinePath) <<
                "# Basic render pipeline: one forward pass straight to the backbuffer.\n"
                "# Extend it (post-processing, MSAA, ...) or delete it to use the built-in fallback.\n"
                "Version: " << kFileVersion << "\n"
                "RenderPipeline:\n"
                "  resources:\n"
                "    - { name: depth, format: D32_FLOAT, size: swapchain }\n"
                "  passes:\n"
                "    - name: forward\n"
                "      type: graphics\n"
                "      color:\n"
                "        - { resource: \"$backbuffer\", load: clear, store: store, clear: [0.1, 0.1, 0.12, 1.0] }\n"
                "      depth: { resource: depth, load: clear, store: dontcare }\n";
            ECHELON_LOG_INFO("[Project] Created basic render pipeline: {}", pipelinePath.string());
        }

        const auto inputPath = project->m_Config.AssetsDirectory / kInputFile;
        if (!fs::exists(fs::symlink_status(inputPath, ec)) && inside(inputPath)) {
            std::string error;
            if (!WriteInputFile(inputPath, DefaultInputActions(), error))
                ECHELON_LOG_ERROR("[Project] Could not create {}: {}", inputPath.string(), error);
        }

        // StartScene is stored relative to the Scenes directory (see OpenScene),
        // so it must not carry a "Scenes/" prefix — that would double the segment
        // when resolved and leave the start scene unloadable.
        project->m_Config.StartScene = defaultSceneRelative;

        if (inside(project->m_ProjectFile) && !project->Save())
            return nullptr;   // already logged

        s_ActiveProject = project;

        // Seed the asset registry from any .meta sidecars so handles referenced
        // by scenes resolve without a prior path-based import.
        AssetManager::Get().RefreshRegistry(project->m_Config.AssetsDirectory);
        return project;
    }

    // ------------------------------------------------------------------
    // Load
    // ------------------------------------------------------------------
    Ref<Project> Project::Load(const fs::path& projectFilePath, bool readOnly) {
        std::error_code ec;
        if (!fs::exists(projectFilePath, ec)) {
            ECHELON_LOG_ERROR("[Project] File not found: {}", projectFilePath.string());
            return nullptr;
        }

        auto project = CreateRef<Project>();
        // Absolute, so assets register under the same path that later lookups use.
        project->m_ProjectFile          = fs::absolute(projectFilePath);
        project->m_Config.RootDirectory = project->m_ProjectFile.parent_path();
        project->DeriveSubPaths();

        try {
            YAML::Node data = YAML::LoadFile(projectFilePath.string());
            WarnIfNewer(data, projectFilePath);
            auto projectNode = data["Project"];   // throws when the file is plain text
            if (!projectNode) {
                ECHELON_LOG_ERROR("[Project] Missing 'Project' root key in {}", projectFilePath.string());
                return nullptr;
            }
            project->m_Config.Name = projectNode["Name"].as<std::string>("Untitled");
            if (projectNode["StartScene"])
                project->m_Config.StartScene = projectNode["StartScene"].as<std::string>("");
            if (projectNode["Renderer"] && projectNode["Renderer"].IsScalar())
                project->m_Config.Renderer = projectNode["Renderer"].Scalar();
        }
        catch (const std::exception& e) {
            ECHELON_LOG_ERROR("[Project] Could not read {}: {}", projectFilePath.string(), e.what());
            return nullptr;
        }

        // The start scene is also where the first save goes, so a downloaded project
        // must not be able to aim it at another file of the user.
        fs::path& startScene = project->m_Config.StartScene;
        if (!readOnly && !startScene.empty() && !project->IsScenePathAllowed(project->ResolveScenePath(startScene))) {
            ECHELON_LOG_ERROR("[Project] Ignoring start scene '{}': it is not a scene inside the project folder {}",
                              startScene.string(), project->m_Config.RootDirectory.string());
            startScene.clear();
        }

        // Ensure directories exist even when loading (defensive)
        if (!readOnly) project->EnsureDirectories();

        s_ActiveProject = project;

        // Seed the asset registry from any .meta sidecars so handles referenced
        // by scenes resolve without a prior path-based import.
        AssetManager::Get().RefreshRegistry(project->m_Config.AssetsDirectory);
        return project;
    }

    // ------------------------------------------------------------------
    // Load or create
    // ------------------------------------------------------------------
    Ref<Project> Project::Open(const fs::path& requestedPath, bool readOnly) {
        const fs::path path = CleanProjectPath(requestedPath);
        const fs::path dir  = ProjectFolder(path);
        if (readOnly && path != dir) return Load(path, true);

        // If the file the user pointed at is missing or broken, a readable project beside it
        // is opened: creating a new one there would replace it.
        for (const fs::path& file : ProjectFiles(path, dir)) {
            ECHELON_LOG_INFO("[Project] Loading {}", file.string());
            if (auto project = Load(file, readOnly)) {
                if (path != dir && file != path)
                    ECHELON_LOG_ERROR("[Project] Could not open {}; opened {} instead", path.string(), file.string());
                return project;
            }
        }
        return nullptr;
    }

    Ref<Project> Project::LoadOrCreate(const fs::path& requestedPath) {
        if (auto project = Open(requestedPath)) return project;

        // Nothing loaded: (re)create a project at the requested location.
        std::error_code ec;
        const fs::path path = CleanProjectPath(requestedPath);
        const fs::path dir  = ProjectFolder(path);
        std::string name = dir.filename().string();
        if (name.empty()) name = "DefaultProject";

        // Move the unreadable files aside: Create would overwrite one of them, and any other
        // could be picked again at the next launch.
        for (const fs::path& file : ProjectFiles(path, dir)) {
            const fs::path backup = BackupFile(file);
            if (backup.empty() || !fs::remove(file, ec)) {
                ECHELON_LOG_ERROR("[Project] Could not back up {}; leaving the project as it is", file.string());
                return nullptr;
            }
            ECHELON_LOG_ERROR("[Project] Replacing project file {}; the old one is kept as {}",
                              file.string(), backup.string());
        }

        ECHELON_LOG_INFO("[Project] Creating new project '{}' at: {}", name, dir.string());
        return Create(dir, name);
    }

    // ------------------------------------------------------------------
    // Save
    // ------------------------------------------------------------------
    bool Project::Save() const {
        if (const fs::path outside = UnconfirmedTarget(GetProjectFilePath()); !outside.empty()) {
            ECHELON_LOG_ERROR("[Project] Not saved: {} is outside the project", outside.string());
            return false;
        }

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Version" << YAML::Value << kFileVersion;
        out << YAML::Key << "Project" << YAML::Value << YAML::BeginMap;

        out << YAML::Key << "Name"       << YAML::Value << m_Config.Name;
        out << YAML::Key << "StartScene" << YAML::Value << m_Config.StartScene.string();
        if (!m_Config.Renderer.empty())
            out << YAML::Key << "Renderer" << YAML::Value << m_Config.Renderer;

        out << YAML::EndMap; // Project
        out << YAML::EndMap; // root

        if (!BackupIfNewer(GetProjectFilePath()) || !WriteFileAtomic(GetProjectFilePath(), out.c_str())) {
            ECHELON_LOG_ERROR("[Project] Could not write to {}", GetProjectFilePath().string());
            return false;
        }

        return true;
    }

    bool Project::SetRenderer(const std::string& name) {
        // Not Save(): it would drop unknown keys and a start scene that Load() ignored.
        const fs::path file = GetProjectFilePath();
        if (const fs::path outside = UnconfirmedTarget(file); !outside.empty()) {
            ECHELON_LOG_ERROR("[Project] Could not save the renderer: {} is outside the project", outside.string());
            return false;
        }
        try {
            YAML::Node data = YAML::LoadFile(file.string());
            YAML::Node projectNode = data["Project"];
            if (!projectNode || !projectNode.IsMap())
                throw std::runtime_error("it has no 'Project' section");
            projectNode["Renderer"] = name;
            if (!data["Version"]) data["Version"] = kFileVersion;   // unknown keys stay, so a newer one does too

            YAML::Emitter out;
            out << data;
            if (!BackupIfNewer(file) || !WriteFileAtomic(file, out.c_str()))
                throw std::runtime_error("the file can't be written");
        }
        catch (const std::exception& e) {
            ECHELON_LOG_ERROR("[Project] Could not save the renderer to {}: {}", file.string(), e.what());
            return false;
        }

        m_Config.Renderer = name;
        return true;
    }

    // ------------------------------------------------------------------
    // Scene Management
    // ------------------------------------------------------------------
    fs::path Project::UnconfirmedTarget(const fs::path& path) const {
        std::error_code ec;
        const fs::path root = fs::weakly_canonical(m_Config.RootDirectory, ec);
        const fs::path real = fs::weakly_canonical(FollowSymlinks(path), ec);
        if (ec) return path;
        return IsInside(real, root) || m_ConfirmedTargets.contains(real) ? fs::path{} : real;
    }

    bool Project::MaySave(const fs::path& path) const {
        const fs::path real = UnconfirmedTarget(path);
        if (real.empty()) return true;
        ECHELON_LOG_ERROR("[Project] Scene not saved: {} is outside the project and was not confirmed", real.string());
        return false;
    }

    Ref<Scene> Project::RestoreScene(const fs::path& copy, const fs::path& target) {
        if (!IsScenePathAllowed(target)) return nullptr;
        auto scene = CreateRef<Scene>();
        if (!SceneSerializer(scene).Deserialize(copy)) return nullptr;
        m_CurrentScene = scene;
        m_CurrentScenePath = target;
        m_SceneOnDisk.reset();   // so the first save backs the original up
        return scene;
    }

    Ref<Scene> Project::NewScene(const std::string& name) {
        m_CurrentScene = CreateRef<Scene>(name);
        m_SceneOnDisk.reset();   // a file already at its path was never read
        // Give the new scene a path so SaveScene() can persist it immediately (it used
        // to be left empty → SaveScene refused, so in-code scenes never saved). Prefer
        // the configured StartScene — this recreates a missing start scene so it reloads
        // next launch — otherwise derive a file from the scene name.
        if (!m_Config.StartScene.empty())
            m_CurrentScenePath = m_Config.ScenesDirectory / m_Config.StartScene;
        else
            m_CurrentScenePath = m_Config.ScenesDirectory / (name + ".ehscene");
        ECHELON_LOG_INFO("[Project] Created new scene: {} -> {}", name, m_CurrentScenePath.string());
        return m_CurrentScene;
    }

    Ref<Scene> Project::OpenScene(const fs::path& path) {
        const fs::path fullPath = ResolveScenePath(path);

        std::error_code ec;
        if (!fs::exists(fullPath, ec)) {
            ECHELON_LOG_ERROR("[Project] Scene file not found: {}", fullPath.string());
            return nullptr;
        }

        // Load through the unified asset pipeline (SceneImporter handles .ehscene).
        // Pass an absolute path so GetHandle does not re-resolve it against the
        // project's Assets directory. forceReload always reads the current file.
        fs::path absPath = fs::absolute(fullPath, ec);
        if (ec) absPath = fullPath;
        const auto onDisk = HashFile(fullPath);   // before loading, so a change meanwhile counts as one
        UUID handle = AssetManager::Get().GetHandle(absPath.string());
        auto scene  = AssetManager::Get().GetAssetAs<Scene>(handle, /*forceReload*/ true);
        if (!scene) {
            ECHELON_LOG_ERROR("[Project] Failed to load scene: {}", fullPath.string());
            return nullptr;
        }

        m_CurrentScene = scene;
        m_CurrentScenePath = fullPath;
        m_SceneOnDisk = onDisk;
        ECHELON_LOG_INFO("[Project] Opened scene: {}", fullPath.string());
        return m_CurrentScene;
    }

    Ref<Scene> Project::OpenStartScene() {
        std::error_code ec;
        const fs::path start = m_Config.StartScene.empty() ? fs::path("Default.ehscene") : m_Config.StartScene;
        fs::path path = ResolveScenePath(start);

        // NewScene() below makes `path` the save target, so nothing readable or unreadable
        // may be there without a backup.
        bool usable = IsScenePathAllowed(path);
        std::optional<size_t> backedUp;
        if (usable && fs::exists(path, ec)) {
            if (auto scene = OpenScene(path)) return scene;

            // A backup beside an outside file would be a write there too: the confirmed save makes it instead.
            const bool outside = !UnconfirmedTarget(path).empty();
            if (!outside) backedUp = HashFile(path);
            const fs::path backup = outside ? fs::path{} : BackupFile(path);
            usable = outside || !backup.empty();
            if (outside)
                ECHELON_LOG_ERROR("[Project] Start scene {} could not be loaded, so an empty scene is open instead",
                                  path.string());
            else if (usable)
                ECHELON_LOG_ERROR("[Project] Start scene {} could not be loaded, so an empty scene is open instead. "
                                  "Saving replaces the file; a copy is kept as {}", path.string(), backup.string());
            else
                ECHELON_LOG_ERROR("[Project] Start scene {} could not be loaded or backed up", path.string());
        } else if (usable && !m_Config.StartScene.empty()) {
            ECHELON_LOG_WARN("[Project] Start scene '{}' is missing; starting with an empty one", start.string());
        }

        if (!usable) {
            int n = 1;
            do path = m_Config.ScenesDirectory / ("Default" + std::to_string(n++) + ".ehscene");
            while (fs::exists(fs::symlink_status(path, ec)));
            ECHELON_LOG_ERROR("[Project] An empty scene is open instead; saving writes it to {}", path.string());
        }

        // Not written to disk here: an empty file is pointless and misleading.
        NewScene("Default Scene");
        m_CurrentScenePath = path;
        m_SceneOnDisk = backedUp;
        return m_CurrentScene;
    }

    Ref<Scene> Project::OpenExistingStartScene() {
        const fs::path path = ResolveScenePath(m_Config.StartScene.empty() ? fs::path("Default.ehscene")
                                                                          : m_Config.StartScene);
        return IsScenePathAllowed(path) ? OpenScene(path) : nullptr;
    }

    bool Project::SaveScene() {
        if (!m_CurrentScene) {
            ECHELON_LOG_ERROR("[Project] No active scene to save.");
            return false;
        }

        if (m_CurrentScenePath.empty()) {
            // Fall back to a name-derived path rather than refusing to save, so a
            // scene created in code (NewScene) still persists.
            m_CurrentScenePath = m_Config.ScenesDirectory / (m_CurrentScene->GetName() + ".ehscene");
            ECHELON_LOG_WARN("[Project] Current scene had no path; defaulting to {}",
                             m_CurrentScenePath.string());
        }

        if (!MaySave(m_CurrentScenePath)) return false;

        // The scene directory may have been removed while the editor was running
        // (e.g. the folder was deleted); recreate it so serialization succeeds.
        std::error_code ec;
        fs::create_directories(m_CurrentScenePath.parent_path(), ec);

        if (!KeepUnknownVersion(m_CurrentScenePath, m_SceneOnDisk)) return false;

        SceneSerializer serializer(m_CurrentScene);
        if (!serializer.Serialize(m_CurrentScenePath)) {
            ECHELON_LOG_ERROR("[Project] Failed to save scene to: {}", m_CurrentScenePath.string());
            return false;
        }

        m_SceneOnDisk = HashFile(m_CurrentScenePath);
        ECHELON_LOG_INFO("[Project] Scene saved: {}", m_CurrentScenePath.string());
        return true;
    }

    bool Project::SaveSceneAs(const fs::path& relativePath) {
        if (!m_CurrentScene) {
            ECHELON_LOG_ERROR("[Project] No active scene to save.");
            return false;
        }

        fs::path fullPath = m_Config.ScenesDirectory / relativePath;

        // Ensure the directory exists
        std::error_code ec;
        if (!MaySave(fullPath)) return false;
        fs::create_directories(fullPath.parent_path(), ec);

        if (!KeepUnknownVersion(fullPath, fullPath == m_CurrentScenePath ? m_SceneOnDisk : std::nullopt)) return false;

        SceneSerializer serializer(m_CurrentScene);
        if (!serializer.Serialize(fullPath)) {
            ECHELON_LOG_ERROR("[Project] Failed to save scene to: {}", fullPath.string());
            return false;
        }

        m_CurrentScenePath = fullPath;
        m_SceneOnDisk = HashFile(fullPath);
        ECHELON_LOG_INFO("[Project] Scene saved as: {}", fullPath.string());
        return true;
    }
}
