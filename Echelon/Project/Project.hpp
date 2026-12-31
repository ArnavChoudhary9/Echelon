#pragma once

/**
 * @file Project.hpp
 * @brief Echelon Project System
 * 
 * Manages project-level state: working directory, sub-directory paths
 * (scenes, resources, builds), and project metadata.
 * 
 * Best Practices:
 *  - A single Project instance is held by the Application; access via Project::Get().
 *  - All filesystem paths are stored as fs::path for portability.
 *  - Project files use the .ehproj extension and are serialized with YAML.
 *  - Sub-directories are lazily created on first save / explicit Init().
 *  - The project path can be supplied via command-line args; if missing,
 *    ApplicationConfig::OpenDefaultProject decides (unset: "./DefaultProject/").
 */

#include "Core/Base.hpp"

#include <string>
#include <filesystem>
#include <optional>
#include <set>

namespace Echelon {
    class Scene;

    /**
     * @brief Holds all paths and metadata for an Echelon project.
     */
    struct ProjectConfig {
        std::string Name        = "Untitled";
        fs::path RootDirectory;                        // The project working directory
        fs::path ScenesDirectory;                     // <Root>/Scenes/
        fs::path AssetsDirectory;                      // <Root>/Assets/
        fs::path ResourcesDirectory;                  // <Root>/Resources/
        fs::path BuildsDirectory;                      // <Root>/Builds/
        fs::path StartScene;                           // Relative path to the start scene
        std::string Renderer;                          // As stored (untrusted); empty = the build's default
    };

    /**
     * @brief Manages the lifecycle of an Echelon project (.ehproj).
     * 
     * Responsibilities:
     *  - Parse / create project files in YAML format.
     *  - Ensure required sub-directories exist.
     *  - Provide accessor for all canonical paths.
     */
    class Project {
    public:
        Project() = default;
        ~Project() = default;

        // ---- Static access (singleton-like, one active project at a time) ----

        /**
         * @brief Get the currently active project.
         * @return Ref<Project> Shared pointer to the active project (may be null).
         */
        static Ref<Project> GetActive() { return s_ActiveProject; }

        /**
         * @brief Set the active project.
         * @param project The project to make active.
         */
        static void SetActive(Ref<Project> project) { s_ActiveProject = project; }

        // ---- Lifecycle ----

        /**
         * @brief Create a brand-new project at the given directory.
         *        Creates sub-directories and writes a default .ehproj file.
         * 
         *        If Assets/Pipelines/Forward.ehpipeline does not exist yet it is seeded
         *        from @p pipelineTemplate, or with the basic forward pipeline when the
         *        template is empty or cannot be copied (an existing file is never overwritten).
         * 
         * @param projectDir       Root directory for the project.
         * @param name             Human-readable project name.
         * @param pipelineTemplate Optional .ehpipeline to copy as the project's render
         *                         pipeline (e.g. <exe>/Renderers/Ray/Templates/Pipelines/HDR.ehpipeline).
         * @return Ref<Project> The newly created project, or nullptr if it could not be written
         *         (the active project is then unchanged).
         */
        static Ref<Project> Create(const fs::path& projectDir, const std::string& name = "Untitled",
                                   const fs::path& pipelineTemplate = {},
                                   const std::string& renderer = {});

        /**
         * @brief Load an existing project from a .ehproj file.
         * 
         * @param projectFilePath Full path to the .ehproj file.
         * @return Ref<Project> The loaded project, or nullptr on failure.
         */
        static Ref<Project> Load(const fs::path& projectFilePath, bool readOnly = false);

        /**
         * @brief Load the project at @p path like LoadOrCreate, but never create or change one.
         *
         * @param readOnly Write nothing at all (not even the sub-folders), for a host that only runs the
         *        project: a named .ehproj file must be that file, not one beside it, and a disallowed
         *        StartScene is kept, so that OpenExistingStartScene() refuses it.
         * @return Ref<Project> The project, or nullptr if none there can be read.
         */
        static Ref<Project> Open(const fs::path& path, bool readOnly = false);

        /**
         * @brief Load the project at @p path (a folder or a .ehproj file). If that file can't be
         *        read, load another .ehproj in the same folder; if none can, create a project
         *        there and keep each unreadable .ehproj as a .bak file.
         *
         * @return Ref<Project> The project, or nullptr if one could be neither loaded nor created.
         */
        static Ref<Project> LoadOrCreate(const fs::path& path);

        /**
         * @brief Save the current project state to its .ehproj file.
         * @return true on success, false on failure.
         */
        bool Save() const;

        // ---- Accessors ----

        const ProjectConfig& GetConfig() const { return m_Config; }
        ProjectConfig& GetConfig() { return m_Config; }

        const fs::path& GetRootDirectory()      const { return m_Config.RootDirectory; }
        const fs::path& GetScenesDirectory()    const { return m_Config.ScenesDirectory; }
        const fs::path& GetAssetsDirectory()    const { return m_Config.AssetsDirectory; }
        const fs::path& GetResourcesDirectory() const { return m_Config.ResourcesDirectory; }
        const fs::path& GetBuildsDirectory()    const { return m_Config.BuildsDirectory; }

        /**
         * @brief Store @p name as the project's renderer. The project file keeps its other keys (not
         *        its comments) and is left alone if it can't be read or written.
         *
         * @return true on success, false on failure.
         */
        bool SetRenderer(const std::string& name);

        /**
         * @brief Get the full path to the .ehproj file (the one the project was loaded from).
         */
        fs::path GetProjectFilePath() const;

        // ---- Scene Management ----

        /**
         * @brief Create a new scene with the given name.
         *        The scene is set as the current scene but not saved to disk until SaveScene() is called.
         * 
         * @param name The name for the new scene.
         * @return Ref<Scene> The newly created scene.
         */
        Ref<Scene> NewScene(const std::string& name = "Untitled Scene");

        /**
         * @brief Open an existing scene from a relative or absolute path.
         *        If the path is relative, it's resolved from the project's Scenes directory.
         *        The loaded scene becomes the current scene.
         * 
         * @param path Path to the scene file (relative to Scenes/ or absolute).
         * @return Ref<Scene> The loaded scene, or nullptr on failure.
         */
        Ref<Scene> OpenScene(const fs::path& path);

        /**
         * @brief Open the configured start scene (Default.ehscene if none is set). If it can't be
         *        opened, an empty scene with a save path takes its place; an existing file at that
         *        path has been backed up first.
         *
         * @return Ref<Scene> The current scene, never null.
         */
        Ref<Scene> OpenStartScene();

        /**
         * @brief Open the start scene as it is: no substitute, no backup, nothing written.
         * @return The scene, or nullptr if it is missing, broken or not allowed.
         */
        Ref<Scene> OpenExistingStartScene();

        /**
         * @brief True if the absolute @p path may be opened and saved as a scene: it is in the
         *        project folder, or only symlinks take it out of there and it leads to a .ehscene.
         */
        bool IsScenePathAllowed(const fs::path& path) const;

        /**
         * @brief Save the current scene to its current path. A file there that is not what this
         *        project last loaded or saved is backed up first; if that fails, nothing is written.
         * 
         * @return true on success, false on failure.
         */
        bool SaveScene();

        /**
         * @brief Save the current scene to a new path (relative to Scenes directory).
         *        Updates the current scene path.
         * 
         * @param relativePath Path relative to the Scenes directory (e.g., "MyScene.ehscene").
         * @return true on success, false on failure.
         */
        bool SaveSceneAs(const fs::path& relativePath);

        /**
         * @brief The real file a save to @p path would write, if that is outside the project folder (only
         *        a link leads there) and was not confirmed yet; else empty. Saves refuse such a path.
         */
        fs::path UnconfirmedTarget(const fs::path& path) const;

        /** @brief Allow saves to @p real, as returned by UnconfirmedTarget, for the rest of this run. */
        void ConfirmOutsideSave(const fs::path& real) { m_ConfirmedTargets.insert(real); }

        /**
         * @brief Make the scene in @p copy the current one, to be saved to @p target. Writes nothing.
         * @return The scene, or nullptr if @p copy can't be read or @p target isn't allowed.
         */
        Ref<Scene> RestoreScene(const fs::path& copy, const fs::path& target);

        /**
         * @brief Get the currently active scene.
         * @return Ref<Scene> The current scene, or nullptr if none is active.
         */
        Ref<Scene> GetCurrentScene() const { return m_CurrentScene; }

        /**
         * @brief Get the path to the current scene file.
         * @return const fs::path& The current scene's file path.
         */
        const fs::path& GetCurrentScenePath() const { return m_CurrentScenePath; }

    private:
        /**
         * @brief Ensure all sub-directories (Scenes, Resources, Builds) exist on disk.
         */
        void EnsureDirectories() const;

        /**
         * @brief Populate derived paths (ScenesDirectory, etc.) from RootDirectory.
         */
        void DeriveSubPaths();

        /** @brief Full path of a scene given relative to Scenes/ (or the root), or absolute. */
        fs::path ResolveScenePath(const fs::path& path) const;

        /** @brief False (and logged) if @p path needs a confirmation it has not had. */
        bool MaySave(const fs::path& path) const;

        ProjectConfig m_Config;
        fs::path m_ProjectFile;
        Ref<Scene> m_CurrentScene;
        fs::path m_CurrentScenePath;
        std::optional<size_t> m_SceneOnDisk;   // content hash of that file as last loaded or saved here
        std::set<fs::path> m_ConfirmedTargets; // outside the project, confirmed for this run

        static Ref<Project> s_ActiveProject;
    };
}
