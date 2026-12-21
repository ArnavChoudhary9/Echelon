#include "Project.hpp"

#include "Core/Log.hpp"
#include "Scene/Scene.hpp"
#include "Scene/SceneSerializer.hpp"
#include "Asset/AssetManager.hpp"

#include "yaml-cpp/yaml.h"

#include <fstream>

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
        fs::create_directories(m_Config.RootDirectory);
        fs::create_directories(m_Config.ScenesDirectory);
        fs::create_directories(m_Config.AssetsDirectory);
        fs::create_directories(m_Config.ResourcesDirectory);
        fs::create_directories(m_Config.BuildsDirectory);
    }

    fs::path Project::GetProjectFilePath() const {
        return m_Config.RootDirectory / (m_Config.Name + ".ehproj");
    }

    // ------------------------------------------------------------------
    // Create
    // ------------------------------------------------------------------
    Ref<Project> Project::Create(const fs::path& projectDir, const std::string& name,
                                 const fs::path& pipelineTemplate) {
        auto project = CreateRef<Project>();

        project->m_Config.Name          = name;
        project->m_Config.RootDirectory = fs::absolute(projectDir);
        project->DeriveSubPaths();
        project->EnsureDirectories();

        // Create a default empty scene if one does not already exist, and adopt
        // it as the current scene so a freshly-created project is immediately
        // usable (and SaveScene() has a valid path to write to).
        auto defaultSceneRelative = std::string("Default.ehscene");
        auto defaultScenePath     = project->m_Config.ScenesDirectory / defaultSceneRelative;
        if (!fs::exists(defaultScenePath)) {
            auto scene = CreateRef<Scene>("Default Scene");
            SceneSerializer serializer(scene);
            serializer.Serialize(defaultScenePath);

            project->m_CurrentScene     = scene;
            project->m_CurrentScenePath = defaultScenePath;
            ECHELON_LOG_INFO("[Project] Created default scene: {}", defaultScenePath.string());
        }

        // Seed the render pipeline from the chosen template, else (or if the copy fails)
        // the basic one below (create only: deleting it later is a valid opt-out).
        auto pipelinePath = project->m_Config.AssetsDirectory / "Pipelines" / "Forward.ehpipeline";
        if (!pipelineTemplate.empty() && !fs::exists(pipelinePath)) {
            fs::create_directories(pipelinePath.parent_path());
            std::error_code ec;
            if (fs::copy_file(pipelineTemplate, pipelinePath, ec))
                ECHELON_LOG_INFO("[Project] Created render pipeline from template {}: {}",
                                 pipelineTemplate.string(), pipelinePath.string());
            else
                ECHELON_LOG_ERROR("[Project] Could not copy pipeline template {} ({}); using the basic pipeline",
                                  pipelineTemplate.string(), ec.message());
        }
        if (!fs::exists(pipelinePath)) {
            fs::create_directories(pipelinePath.parent_path());
            std::ofstream(pipelinePath) <<
                "# Basic render pipeline: one forward pass straight to the backbuffer.\n"
                "# Extend it (post-processing, MSAA, ...) or delete it to use the built-in fallback.\n"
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

        // StartScene is stored relative to the Scenes directory (see OpenScene),
        // so it must not carry a "Scenes/" prefix — that would double the segment
        // when resolved and leave the start scene unloadable.
        project->m_Config.StartScene = defaultSceneRelative;

        project->Save();

        s_ActiveProject = project;

        // Seed the asset registry from any .meta sidecars so handles referenced
        // by scenes resolve without a prior path-based import.
        AssetManager::Get().RefreshRegistry(project->m_Config.AssetsDirectory);
        return project;
    }

    // ------------------------------------------------------------------
    // Load
    // ------------------------------------------------------------------
    Ref<Project> Project::Load(const fs::path& projectFilePath) {
        if (!fs::exists(projectFilePath)) {
            ECHELON_LOG_ERROR("[Project] File not found: {}", projectFilePath.string());
            return nullptr;
        }

        YAML::Node data;
        try {
            data = YAML::LoadFile(projectFilePath.string());
        }
        catch (const YAML::Exception& e) {
            ECHELON_LOG_ERROR("[Project] YAML parse error: {}", e.what());
            return nullptr;
        }

        auto projectNode = data["Project"];
        if (!projectNode) {
            ECHELON_LOG_ERROR("[Project] Missing 'Project' root key in {}", projectFilePath.string());
            return nullptr;
        }

        auto project = CreateRef<Project>();
        project->m_Config.Name          = projectNode["Name"].as<std::string>("Untitled");
        project->m_Config.RootDirectory = projectFilePath.parent_path();
        project->DeriveSubPaths();

        if (projectNode["StartScene"])
            project->m_Config.StartScene = projectNode["StartScene"].as<std::string>("");

        // Ensure directories exist even when loading (defensive)
        project->EnsureDirectories();

        s_ActiveProject = project;

        // Seed the asset registry from any .meta sidecars so handles referenced
        // by scenes resolve without a prior path-based import.
        AssetManager::Get().RefreshRegistry(project->m_Config.AssetsDirectory);
        return project;
    }

    // ------------------------------------------------------------------
    // Save
    // ------------------------------------------------------------------
    bool Project::Save() const {
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Project" << YAML::Value << YAML::BeginMap;

        out << YAML::Key << "Name"       << YAML::Value << m_Config.Name;
        out << YAML::Key << "StartScene" << YAML::Value << m_Config.StartScene.string();

        out << YAML::EndMap; // Project
        out << YAML::EndMap; // root

        std::ofstream fout(GetProjectFilePath());
        if (!fout.is_open()) {
            ECHELON_LOG_ERROR("[Project] Could not write to {}", GetProjectFilePath().string());
            return false;
        }

        fout << out.c_str();
        return true;
    }

    // ------------------------------------------------------------------
    // Scene Management
    // ------------------------------------------------------------------
    Ref<Scene> Project::NewScene(const std::string& name) {
        m_CurrentScene = CreateRef<Scene>(name);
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
        fs::path fullPath;

        if (path.is_absolute()) {
            fullPath = path;
        } else {
            // Relative paths resolve against the Scenes directory first. Fall back
            // to the project root so legacy "Scenes/<name>" values (which would
            // otherwise double the Scenes segment) still resolve. If neither
            // exists, keep the canonical Scenes path for a clear error message.
            fullPath = m_Config.ScenesDirectory / path;
            if (!fs::exists(fullPath)) {
                fs::path rootRelative = m_Config.RootDirectory / path;
                if (fs::exists(rootRelative))
                    fullPath = rootRelative;
            }
        }

        if (!fs::exists(fullPath)) {
            ECHELON_LOG_ERROR("[Project] Scene file not found: {}", fullPath.string());
            return nullptr;
        }

        // Load through the unified asset pipeline (SceneImporter handles .ehscene).
        // Pass an absolute path so GetHandle does not re-resolve it against the
        // project's Assets directory. forceReload always reads the current file.
        std::error_code ec;
        fs::path absPath = fs::absolute(fullPath, ec);
        if (ec) absPath = fullPath;
        UUID handle = AssetManager::Get().GetHandle(absPath.string());
        auto scene  = AssetManager::Get().GetAssetAs<Scene>(handle, /*forceReload*/ true);
        if (!scene) {
            ECHELON_LOG_ERROR("[Project] Failed to load scene: {}", fullPath.string());
            return nullptr;
        }

        m_CurrentScene = scene;
        m_CurrentScenePath = fullPath;
        ECHELON_LOG_INFO("[Project] Opened scene: {}", fullPath.string());
        return m_CurrentScene;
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

        // The scene directory may have been removed while the editor was running
        // (e.g. the folder was deleted); recreate it so serialization succeeds.
        std::error_code ec;
        fs::create_directories(m_CurrentScenePath.parent_path(), ec);

        SceneSerializer serializer(m_CurrentScene);
        if (!serializer.Serialize(m_CurrentScenePath)) {
            ECHELON_LOG_ERROR("[Project] Failed to save scene to: {}", m_CurrentScenePath.string());
            return false;
        }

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
        fs::create_directories(fullPath.parent_path());

        SceneSerializer serializer(m_CurrentScene);
        if (!serializer.Serialize(fullPath)) {
            ECHELON_LOG_ERROR("[Project] Failed to save scene to: {}", fullPath.string());
            return false;
        }

        m_CurrentScenePath = fullPath;
        ECHELON_LOG_INFO("[Project] Scene saved as: {}", fullPath.string());
        return true;
    }
}
