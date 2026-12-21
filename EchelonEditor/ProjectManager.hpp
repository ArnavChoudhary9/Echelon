#pragma once

/**
 * @file ProjectManager.hpp
 * @brief File-menu project actions: New Project dialog, Open Project, Open Recent.
 *
 * Nothing here swaps the running project in place. Creating or choosing a project
 * publishes ProjectSwitchRequestedEvent; the EditorLayer asks to save the scene and
 * then relaunches the editor into that project (fresh process, no stale GPU/asset state).
 *
 * OS pickers (FileDialog) block until the user answers, so they run on a detached
 * worker thread and are polled each frame: the editor keeps drawing meanwhile.
 */

#include "EditorContext.hpp"
#include "MessageModal.hpp"
#include "RecentProjects.hpp"

#include "Echelon/Platform/FileDialog.hpp"
#include "Echelon/Renderer/RendererLoader.hpp"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <thread>

class ProjectManager {
public:
    ProjectManager() { m_Recent.Load(); }

    /** @brief Put a project at the top of File → Open Recent (call on startup). */
    void RecordOpened(const fs::path& projectDir) { m_Recent.Add(projectDir); }

    void RequestNewProject()  { m_OpenNewPopup = true; }
    void RequestOpenProject() {
        StartPick(PickKind::OpenProject, [start = DefaultLocation()] {
            return FileDialog::OpenFile({ { "Echelon project", "ehproj" } }, start);
        });
    }

    /** @brief Menu items; call inside ImGui::BeginMenu("File"). */
    void DrawMenuItems() {
        if (ImGui::MenuItem("New Project...", "Ctrl+Shift+N")) RequestNewProject();
        if (ImGui::MenuItem("Open Project...", "Ctrl+O", false, !m_Pick)) RequestOpenProject();
        if (ImGui::BeginMenu("Open Recent", !m_Recent.Get().empty())) {
            const fs::path current = CurrentProjectDir();
            for (const auto& dir : m_Recent.Get()) {
                const std::string label = dir.filename().string() + "##" + dir.string();
                if (ImGui::MenuItem(label.c_str(), nullptr, false, dir != current))
                    PublishEvent(ProjectSwitchRequestedEvent{ dir });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", dir.string().c_str());
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Clear Recent")) m_Recent.Clear();
            ImGui::EndMenu();
        }
    }

    /** @brief Popups + picker polling; call every frame at the root ImGui ID stack. */
    void DrawModals() {
        PollPick();
        m_MessageDrawn = false;
        DrawNewProjectModal();
        if (!m_MessageDrawn) m_Message.Draw();
    }

private:
    // ------------------------------------------------------------------
    // Background OS picker
    // ------------------------------------------------------------------
    enum class PickKind { Location, OpenProject };

    struct Pick {
        PickKind               Kind;
        std::atomic<bool>      Done{ false };
        FileDialog::Result     Result;
    };

    void StartPick(PickKind kind, std::function<FileDialog::Result()> fn) {
        if (m_Pick) return;   // one OS dialog at a time
        auto pick = std::make_shared<Pick>();
        pick->Kind = kind;
        m_Pick = pick;
        // Detached so quitting while a dialog is open doesn't block on it.
        std::thread([pick, fn = std::move(fn)] {
            pick->Result = fn();
            pick->Done   = true;
        }).detach();
    }

    void PollPick() {
        if (!m_Pick || !m_Pick->Done) return;
        const auto pick = std::move(m_Pick);
        const auto& r = pick->Result;

        if (r.Status == FileDialog::DialogStatus::Error) {
            m_Message.Show("File dialog unavailable",
                           "Couldn't open the system file dialog:\n" + r.Error +
                           "\n\nType the path instead.");
            return;
        }
        if (!r) return;   // cancelled

        if (pick->Kind == PickKind::Location) {
            CopyTo(m_Location, r.Path.string());
        } else if (r.Path.extension() != ".ehproj") {
            m_Message.Show("Not a project", "Pick a .ehproj file.");
        } else {
            PublishEvent(ProjectSwitchRequestedEvent{ r.Path });
        }
    }

    // ------------------------------------------------------------------
    // New Project dialog
    // ------------------------------------------------------------------
    static constexpr const char* kNewPopup = "New Project";

    void DrawNewProjectModal() {
        if (m_OpenNewPopup) {
            m_OpenNewPopup = false;
            ResetNewProjectForm();
            ImGui::OpenPopup(kNewPopup);
        }

        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
        // Fixed width, height grows with the (wrapped) preset description.
        const float width = ImGui::GetFontSize() * 34.0f;
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, FLT_MAX));
        if (!ImGui::BeginPopupModal(kNewPopup, nullptr,
                                    ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
            return;

        const float labelW = ImGui::GetFontSize() * 6.0f;
        auto label = [&](const char* text) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(text);
            ImGui::SameLine(labelW);
        };

        label("Name");
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##Name", m_Name, sizeof(m_Name));

        label("Location");
        const float browseW = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetNextItemWidth(-(browseW + ImGui::GetStyle().ItemSpacing.x));
        ImGui::InputText("##Location", m_Location, sizeof(m_Location));
        ImGui::SameLine();
        ImGui::BeginDisabled(m_Pick != nullptr);
        if (ImGui::Button("Browse...")) {
            StartPick(PickKind::Location, [start = fs::path(m_Location)] {
                return FileDialog::PickFolder(start);
            });
        }
        ImGui::EndDisabled();

        label("Pipeline");
        ImGui::SetNextItemWidth(-1.0f);
        const char* preview = m_Templates.empty() ? "Basic (built-in)"
                                                  : m_Templates[m_TemplateIndex].Name.c_str();
        if (ImGui::BeginCombo("##Pipeline", preview)) {
            for (int i = 0; i < static_cast<int>(m_Templates.size()); ++i) {
                if (ImGui::Selectable(m_Templates[i].Name.c_str(), i == m_TemplateIndex))
                    m_TemplateIndex = i;
                if (ImGui::IsItemHovered() && !m_Templates[i].Description.empty())
                    ImGui::SetTooltip("%s", m_Templates[i].Description.c_str());
            }
            ImGui::EndCombo();
        }
        if (!m_Templates.empty() && !m_Templates[m_TemplateIndex].Description.empty()) {
            ImGui::Dummy(ImVec2(labelW - ImGui::GetStyle().ItemSpacing.x, 0.0f));
            ImGui::SameLine();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
            ImGui::TextDisabled("%s", m_Templates[m_TemplateIndex].Description.c_str());
            ImGui::PopTextWrapPos();
        }

        const fs::path target = fs::path(m_Location) / m_Name;
        const std::string problem = Validate(target);

        ImGui::Spacing();
        if (problem.empty())
            ImGui::TextDisabled("Creates %s", target.string().c_str());
        else
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", problem.c_str());
        ImGui::Separator();

        ImGui::BeginDisabled(!problem.empty() || m_Pick != nullptr);
        if (ImGui::Button("Create", ImVec2(120, 0)) ||
            (problem.empty() && !m_Pick && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
            if (CreateProject(target)) ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();

        // Nested inside this modal: opening it at the root would close the form.
        m_Message.Draw();
        m_MessageDrawn = true;

        ImGui::EndPopup();
    }

    std::string Validate(const fs::path& target) const {
        const std::string name = m_Name;
        if (name.empty()) return "Enter a project name.";
        if (name == "." || name == ".." || name.find_first_of("/\\") != std::string::npos)
            return "The name can't contain '/' or '\\' or be '.' / '..'.";
        std::error_code ec;
        if (m_Location[0] == '\0') return "Choose a location.";
        if (!fs::is_directory(m_Location, ec)) return "The location folder doesn't exist.";
        if (fs::exists(target, ec)) {
            for (const auto& e : fs::directory_iterator(target, ec))
                if (e.path().extension() == ".ehproj")
                    return "A project already exists there. Use File > Open Project.";
            if (!fs::is_empty(target, ec)) return "That folder already exists and isn't empty.";
        }
        return {};
    }

    bool CreateProject(const fs::path& target) {
        const fs::path templ = m_Templates.empty() ? fs::path{} : m_Templates[m_TemplateIndex].Path;
        try {
            if (!Project::Create(target, m_Name, templ)) throw std::runtime_error("Project::Create failed");
        } catch (const std::exception& e) {
            m_Message.Show("Couldn't create project", target.string() + "\n\n" + e.what());
            return false;
        }
        PublishEvent(ProjectSwitchRequestedEvent{ target });
        return true;
    }

    // ------------------------------------------------------------------
    // Pipeline presets: every *.ehpipeline shipped in <exe>/Templates/Pipelines
    // ------------------------------------------------------------------
    struct Template {
        std::string Name;          // file stem, e.g. "HDR"
        std::string Description;   // the file's leading '#' comment lines, joined
        fs::path    Path;
    };

    void ResetNewProjectForm() {
        CopyTo(m_Name, "NewProject");
        CopyTo(m_Location, DefaultLocation().string());

        m_Templates.clear();
        m_TemplateIndex = 0;
        std::error_code ec;
        const fs::path dir = RendererLoader::ExecutableDir() / "Templates" / "Pipelines";
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.path().extension() != ".ehpipeline") continue;
            Template t{ e.path().stem().string(), {}, e.path() };
            std::ifstream in(e.path());
            for (std::string line; std::getline(in, line) && line.rfind('#', 0) == 0;) {
                const size_t text = line.find_first_not_of("# ");
                if (text == std::string::npos) continue;
                if (!t.Description.empty()) t.Description += ' ';
                t.Description += line.substr(text);
            }
            m_Templates.push_back(std::move(t));
        }
        // None → Basic → HDR reads as "least to most"; unknown presets go last, by name.
        auto rank = [](const std::string& n) {
            return n == "None" ? 0 : n == "Basic" ? 1 : n == "HDR" ? 2 : 3;
        };
        std::sort(m_Templates.begin(), m_Templates.end(), [&](const Template& a, const Template& b) {
            return rank(a.Name) != rank(b.Name) ? rank(a.Name) < rank(b.Name) : a.Name < b.Name;
        });
        for (int i = 0; i < static_cast<int>(m_Templates.size()); ++i)
            if (m_Templates[i].Name == "Basic") m_TemplateIndex = i;   // default: bare pipeline
    }

    // ------------------------------------------------------------------
    // Helpers
    // ------------------------------------------------------------------
    static fs::path CurrentProjectDir() {
        auto project = Application::Get().GetProject();
        return project ? fs::absolute(project->GetConfig().RootDirectory).lexically_normal() : fs::path{};
    }

    // Next to the current project, else the home folder.
    static fs::path DefaultLocation() {
        const fs::path current = CurrentProjectDir();
        if (!current.empty()) return current.parent_path();
        if (const char* home = std::getenv("HOME")) return home;
        return fs::current_path();
    }

    template <size_t N>
    static void CopyTo(char (&buf)[N], const std::string& s) {
        std::strncpy(buf, s.c_str(), N - 1);
        buf[N - 1] = '\0';
    }

    RecentProjects        m_Recent;
    MessageModal          m_Message;
    std::shared_ptr<Pick> m_Pick;

    bool                  m_OpenNewPopup = false;
    bool                  m_MessageDrawn = false;
    char                  m_Name[128]     = {};
    char                  m_Location[1024] = {};
    std::vector<Template> m_Templates;
    int                   m_TemplateIndex = 0;
};
