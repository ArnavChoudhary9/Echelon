#pragma once

/**
 * @file EditorLayer.hpp
 * @brief Editor coordinator overlay: owns shared state, drives the scene render,
 *        hosts the dockspace, and translates bus commands into play-mode actions.
 *
 * The editor is split into independent Panel overlays (Toolbar/Viewport/Hierarchy/
 * Inspector/Stats). This layer is the one non-panel overlay: it owns the single
 * EditorContext, performs one-time setup (scene, renderer, icons),
 * runs the editor camera + scene render each frame, builds the dockspace + menu,
 * and subscribes to the EventBus to execute transport commands and track selection.
 * Panels are pushed onto the layer stack in OnAttach and communicate only via the
 * shared context + the bus — never with each other directly.
 */

#include "Echelon/Echelon.hpp"
#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Platform/OS.hpp"

#include "EditorContext.hpp"
#include "Panels/ToolbarPanel.hpp"
#include "Panels/ViewportPanel.hpp"
#include "Panels/HierarchyPanel.hpp"
#include "Panels/InspectorPanel.hpp"
#include "Panels/StatsPanel.hpp"
#include "Panels/ContentBrowserPanel.hpp"
#include "Panels/ConsolePanel.hpp"
#include "Panels/InputPanel.hpp"
#include "ProjectManager.hpp"
#include "Recovery.hpp"
#include "Theme.hpp"

#include "imgui.h"
#include "imgui_internal.h"   // DockBuilder* for the first-run default layout, dock nodes for the panels' corners
#include "backends/imgui_impl_glfw.h"   // the display's scale
#include "ImGuizmo.h"

// stb_image: declarations only (implementation is compiled into libEchelon).
#include "stb_image.h"

#include <entt/entt.hpp>
#include <cstdlib>
#include <stdexcept>
#include <optional>
#include <vector>
#include <string>
#include <filesystem>

using namespace Echelon;

class EditorLayer : public Overlay {
public:
    EditorLayer() : Overlay() {}
    virtual ~EditorLayer() {}

    virtual void OnAttach() override {
        m_Ctx = CreateRef<EditorContext>();
        m_Runtime.SetMaterialWriteHook([this](const Ref<Material>& material, const UUID& handle,
                                              const std::string& source) {
            m_Ctx->Materials.BeforeScriptWrite(material, handle, source);
        });

        auto& window = Application::Get().GetWindow();

        // ---- Fonts (must be loaded before the first BeginFrame builds the atlas) ----
        {
            ImGuiIO& io = ImGui::GetIO();
            const fs::path fonts = RendererLoader::ExecutableDir() / "EditorResources/Fonts/opensans";
            m_ClassicBold = io.Fonts->AddFontFromFileTTF((fonts / "OpenSans-Bold.ttf").string().c_str(), 28.0f);
            m_ClassicFont = io.FontDefault = io.Fonts->AddFontFromFileTTF(
                (fonts / "OpenSans-Regular.ttf").string().c_str(), 28.0f);
        }
        m_ThemeFont = LoadFont("inter/Inter-Regular.ttf");
        m_ThemeBold = LoadFont("inter/Inter-SemiBold.ttf");
        g_EngineStyle = ImGui::GetStyle();
        ApplyTheme(LoadThemeChoice());

        // ---- Panel layout: per user, starting from the shipped one (ImGui reads it at the first BeginFrame) ----
        if (const fs::path config = OS::GetUserConfigDir(); !config.empty()) {
            m_LayoutFile = (config / "imgui.ini").string();
            std::error_code ec;   // an existing layout stays; without either, the built-in one is used
            CopyWritable(RendererLoader::ExecutableDir() / "imgui.ini", m_LayoutFile, ec);
            ImGui::GetIO().IniFilename = m_LayoutFile.c_str();
            m_Ctx->GizmoFile = config / "gizmo.yaml";
            m_Ctx->Gizmo.Load(m_Ctx->GizmoFile);
        }

        // ---- Load or create scene ----
        auto project = Application::Get().GetProject();
        if (project) {
            m_Ctx->EditScene = project->GetCurrentScene();
            if (!m_Ctx->EditScene && !project->GetConfig().StartScene.empty())
                m_Ctx->EditScene = project->OpenScene(project->GetConfig().StartScene);
            if (!m_Ctx->EditScene)
                m_Ctx->EditScene = project->NewScene("Editor Scene");
        } else {
            m_Ctx->EditScene = CreateRef<Scene>("Editor Scene");
        }
        m_Ctx->ActiveScene = m_Ctx->EditScene;

        if (project) {
            const fs::path base = Recovery::Folder(OS::GetUserStateDir(), project->GetRootDirectory());
            m_OwnRecovery     = Recovery::New(base);
            m_OfferedRecovery = Recovery::Find(base);
            m_OfferRecovery   = !m_OfferedRecovery.empty();
        }

        Renderer::Get().SetWindowOutput(false);   // the Viewport panel shows the picture

        // ---- Editor camera ----
        m_Ctx->EditorCamera.SetPerspective(60.0f, 0.1f, 1000.0f);
        m_Ctx->EditorCamera.SetViewportSize(window.GetWidth(), window.GetHeight());
        m_Ctx->EditorCamera.SetPosition(m_Ctx->EditorPos);
        m_Ctx->EditorCamera.SetRotation(m_Ctx->EditorRot);

        // ---- Toolbar icons ----
        LoadIconSet(m_Ctx->DarkIcons,  "", "_dark");
        LoadIconSet(m_Ctx->LightIcons, "", "_light");

        // ---- Content-browser icons ----
        m_Ctx->DirIcon  = LoadIcon("EditorResources/Icons/DirectoryIcon.png");
        m_Ctx->FileIcon = LoadIcon("EditorResources/Icons/FileIcon.png");

        LoadIconSet(m_Ctx->FlatIcons, "Flat/", "");
        for (size_t i = 0; i < kFileKinds.size(); ++i)
            m_Ctx->FileIcons[i] = LoadIcon((std::string("EditorResources/Icons/Flat/") + kFileKinds[i].Icon + ".png").c_str());

        // ---- Viewport icons ----
        const char* const viewportIcons[] = { "viewport_sun", "viewport_point", "viewport_spot", "viewport_camera" };
        for (size_t i = 0; i < m_Ctx->ViewportIcons.size(); ++i)
            m_Ctx->ViewportIcons[i] = LoadIcon((std::string("EditorResources/Icons/Flat/") + viewportIcons[i] + ".png").c_str());

        // ---- Console icons ----
        const char* const logIcons[] = { "log_debug", "log_info", "log_warn", "log_error" };
        for (size_t i = 0; i < m_Ctx->LogIcons.size(); ++i)
            m_Ctx->LogIcons[i] = LoadIcon((std::string("EditorResources/Icons/Flat/") + logIcons[i] + ".png").c_str());

        // ---- Bus subscriptions (RAII: auto-unsubscribe on destruction) ----
        m_CmdSub = OnMessage<EditorCommandEvent>([this](const EditorCommandEvent& e) {
            OnCommand(e.Action);
        });
        m_SelSub = OnMessage<EntitySelectedEvent>([this](const EntitySelectedEvent& e) {
            m_Ctx->Selection = e.Entity;
        });
        m_SceneLoadSub = OnMessage<SceneLoadRequestedEvent>([this](const SceneLoadRequestedEvent& e) {
            // Loading replaces the scene, so the prompt asks first (see OnImGUIRender).
            if (!m_Ctx->IsPlaying && Application::Get().GetProject()) m_PendingSceneLoad = e.Path;
        });
        m_MeshSpawnSub = OnMessage<MeshSpawnRequestedEvent>([this](const MeshSpawnRequestedEvent& e) {
            OnSpawnMesh(e.MeshSource);
        });
        m_ProjectSwitchSub = OnMessage<ProjectSwitchRequestedEvent>([this](const ProjectSwitchRequestedEvent& e) {
            m_PendingProjectSwitch = e.Project;
        });
        m_RendererSwitchSub = OnMessage<RendererSwitchRequestedEvent>([this](const RendererSwitchRequestedEvent& e) {
            // Refused here, before the prompt saves and restarts for nothing.
            auto project = Application::Get().GetProject();
            if (const fs::path outside = project ? project->UnconfirmedTarget(project->GetProjectFilePath()) : fs::path{};
                !outside.empty()) {
                Console::Print(LogLevel::Error, "The renderer was not changed: the project file is outside the project: " +
                                                outside.string());
                PublishEvent(ShowConsoleEvent{});
                return;
            }
            m_PendingRenderer = e.Renderer;
        });

        // ---- Project manager (File > New / Open / Open Recent) ----
        if (auto project = Application::Get().GetProject())
            m_ProjectManager.RecordOpened(project->GetConfig().RootDirectory);

        // ---- Spawn the panels as overlays (they share m_Ctx, talk via the bus) ----
        m_Toolbar        = CreateRef<ToolbarPanel>(m_Ctx);
        m_Viewport       = CreateRef<ViewportPanel>(m_Ctx);
        m_Hierarchy      = CreateRef<HierarchyPanel>(m_Ctx);
        m_Inspector      = CreateRef<InspectorPanel>(m_Ctx);
        m_Stats          = CreateRef<StatsPanel>(m_Ctx);
        m_ContentBrowser = CreateRef<ContentBrowserPanel>(m_Ctx);
        m_Console        = CreateRef<ConsolePanel>(m_Ctx);
        m_Input          = CreateRef<InputPanel>(m_Ctx);
        auto& app = Application::Get();
        app.PushOverlay(m_Viewport);
        app.PushOverlay(m_Hierarchy);
        app.PushOverlay(m_Inspector);
        app.PushOverlay(m_Stats);
        app.PushOverlay(m_ContentBrowser);
        app.PushOverlay(m_Console);          // after the Content Browser: docks beside it
        app.PushOverlay(m_Toolbar);
        app.PushOverlay(m_Input);
    }

    virtual void OnDetach() override {
        // Saving on exit is NOT automatic: the exit-confirmation modal (see
        // DrawExitModal) is responsible for persisting the scene when the user asks.
        // Closing without saving must discard changes, so nothing is written here.
        m_CmdSub.Reset();
        m_SelSub.Reset();
        m_SceneLoadSub.Reset();
        m_MeshSpawnSub.Reset();
        m_ProjectSwitchSub.Reset();
        m_RendererSwitchSub.Reset();
        m_Runtime.Stop();   // before the context releases the play scene
        m_Ctx = nullptr;
    }

    virtual void OnUpdate(float deltaTime) override {
        ECHELON_PROFILE_FUNCTION();
        // Here, as ImGui's style must not change while a frame is being built.
        if (m_PendingTheme) {
            ApplyTheme(*m_PendingTheme);
            SaveThemeChoice(m_PendingTheme->Name);
            m_PendingTheme = nullptr;
        } else if (DisplayScale() != m_ThemeScale) {   // moved to another display
            ApplyTheme(FindTheme(m_ThemeName));
        }
        m_Ctx->LastDeltaTime = deltaTime;

        if (Recovery::TestCrashRequested()) throw std::runtime_error("test crash (ECHELON_TEST_CRASH_FILE)");

        SyncViewportSize();

        // Not under a popup: a locked cursor couldn't reach it.
        const bool scriptInput = m_Ctx->ViewportFocused && !PromptPending() && !AnyPopupOpen();
        if (m_Ctx->IsPlaying) {
            m_Runtime.SetInputEnabled(scriptInput);
            m_Runtime.SetMouseOrigin(m_Ctx->ViewportOrigin);
            if (m_Ctx->ViewportClicked) m_Runtime.CaptureCursor();
            m_Runtime.Tick(deltaTime);
            if (m_Runtime.IsPaused() && !m_Ctx->IsPaused) SetPaused(true);   // a script error paused it
        } else {
            UpdateEditorCamera(deltaTime);
        }
        m_Ctx->ViewportClicked = false;
        m_GameHasInput = m_Ctx->IsPlaying && !m_Ctx->IsPaused && scriptInput;
        SyncImGuiWithScripts(m_GameHasInput);

        RenderScene();
    }

    virtual void OnCrash() override {
        auto project = Application::Get().GetProject();
        if (!m_Ctx || !project) return;
        if (Recovery::Write(m_OwnRecovery, *project, m_Ctx->Materials, m_RestoredRecovery))
            std::fprintf(stderr, "Unsaved work was copied to %s\n", m_OwnRecovery.string().c_str());
    }

    virtual void OnEvent(Event& event) override {
        EventDispatcher dispatcher(event);

        // Focus changes a frame after a click, so a press or wheel over another panel is stopped here.
        const EventType type = event.GetEventType();
        const bool elsewhere = !m_Ctx->ViewportHovered && !m_Ctx->CursorLocked &&
                               (type == EventType::MouseButtonPressed || type == EventType::MouseScrolled);
        if (!elsewhere) m_Runtime.OnInputEvent(event);

        // Intercept the window-close request: veto the immediate shutdown (return
        // true = Handled) and raise the confirm modal instead. The app cancels the
        // OS close when it sees the event was handled (Application::OnWindowClose).
        dispatcher.Dispatch<WindowCloseEvent>([this](WindowCloseEvent&) {
            if (m_OfferRecovery) return false;   // nothing was changed yet; offered again next time
            m_ExitRequested = true;
            return true;
        });

        // Accumulate mouse delta whenever the camera is active (Alt or free-cam),
        // regardless of which panel is hovered. Edit mode only.
        dispatcher.Dispatch<MouseMovedEvent>([this](MouseMovedEvent& e) {
            if (!m_Ctx->IsPlaying && m_Ctx->CameraActive()) {
                m_MouseDeltaX += e.GetX() - m_LastMouseX;
                m_MouseDeltaY += e.GetY() - m_LastMouseY;
            }
            m_LastMouseX = e.GetX();
            m_LastMouseY = e.GetY();
            return false;
        });

        dispatcher.Dispatch<MouseScrolledEvent>([this](MouseScrolledEvent& e) {
            // Viewport only: scrolling a panel (e.g. the Console) must not dolly the camera.
            if (!m_Ctx->IsPlaying && m_Ctx->CameraActive() && m_Ctx->ViewportHovered)
                m_ScrollDelta += e.GetYOffset();
            return false;
        });

        dispatcher.Dispatch<KeyPressedEvent>([this](KeyPressedEvent& e) {
            if (e.GetRepeatCount() != 0) return false;
            // Ctrl shortcuts stay off while typing in the Console, but not in other text
            // fields: Ctrl+S must still save while e.g. an entity is being renamed.
            const bool ctrl = !m_Ctx->ConsoleInputActive &&
                              (Input::IsKeyPressed(Key::LeftControl) ||
                               Input::IsKeyPressed(Key::RightControl));
            // Ctrl+S saves the active scene (matches the File-menu accelerator). Not while the game
            // has the input: it may use these keys itself.
            if (ctrl && !m_GameHasInput && e.GetKeyCode() == Key::S) {
                if (!PromptPending()) RequestSave();
                else if (!m_OfferRecovery && !m_ConfirmSave && OutsideTarget().empty()) RequestSave();
                return false;
            }
            // A second dialog would fight an open prompt for the screen.
            if (PromptPending()) return false;
            const bool shift = Input::IsKeyPressed(Key::LeftShift) ||
                               Input::IsKeyPressed(Key::RightShift);
            if (ctrl && !m_GameHasInput) {
                if (shift && e.GetKeyCode() == Key::N) { m_ProjectManager.RequestNewProject();  return false; }
                if (e.GetKeyCode() == Key::O)          { m_ProjectManager.RequestOpenProject(); return false; }
            }
            // Ctrl+P toggles play/edit, F1 the free camera; plain P and ` are the game's. Not under a
            // popup. Routed through the bus like the toolbar.
            if (ctrl && e.GetKeyCode() == Key::P && !AnyPopupOpen())
                PublishEvent(EditorCommandEvent{ m_Ctx->IsPlaying ? EditorAction::Stop
                                                                  : EditorAction::Play });
            if (e.GetKeyCode() == Key::F1)
                m_Ctx->FreeCam = !m_Ctx->FreeCam;
            // G/R/S pick the handle. Not while the keys mean something else: the camera (S is back),
            // the game, text, a popup, a Ctrl shortcut or the Input panel.
            if ((m_Ctx->ViewportHovered || m_Ctx->ViewportFocused) && !m_Ctx->BindingInput &&
                !(m_Ctx->IsPlaying && !m_Ctx->IsPaused) && !m_Ctx->CameraDriven() && !AnyPopupOpen() &&
                !ImGui::GetIO().WantTextInput &&
                !Input::IsKeyPressed(Key::LeftControl) && !Input::IsKeyPressed(Key::RightControl)) {
                if (e.GetKeyCode() == Key::G) m_Ctx->Gizmo.Mode = GizmoMode::Move;
                if (e.GetKeyCode() == Key::R) m_Ctx->Gizmo.Mode = GizmoMode::Rotate;
                if (e.GetKeyCode() == Key::S) m_Ctx->Gizmo.Mode = GizmoMode::Scale;
            }
            return false;
        });
    }

    // ---- Dockspace host + menu bar (runs before any panel's OnImGUIRender) ----
    virtual void OnImGUIBegin() override {
        ImGuizmo::BeginFrame();
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::SetNextWindowViewport(vp->ID);

        ImGuiWindowFlags hostFlags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize   | ImGuiWindowFlags_NoMove     |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
            ImGuiWindowFlags_NoDocking  | ImGuiWindowFlags_MenuBar;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(g_Theme.DockPadding, g_Theme.DockPadding));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, g_Theme.Gap);
        ImGui::Begin("Echelon##DockSpaceHost", nullptr, hostFlags);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                m_ProjectManager.DrawMenuItems();
                ImGui::Separator();
                if (ImGui::MenuItem("Save Scene", "Ctrl+S")) RequestSave();
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) m_ExitRequested = true;   // routed through the confirm modal
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View")) {
                if (m_Hierarchy)      ImGui::MenuItem("Hierarchy",        nullptr, m_Hierarchy->OpenPtr());
                if (m_Inspector)      ImGui::MenuItem("Inspector",        nullptr, m_Inspector->OpenPtr());
                if (m_Stats)          ImGui::MenuItem("Stats",            nullptr, m_Stats->OpenPtr());
                if (m_ContentBrowser) ImGui::MenuItem("Content Browser",  nullptr, m_ContentBrowser->OpenPtr());
                if (m_Console)        ImGui::MenuItem("Console",          nullptr, m_Console->OpenPtr());
                if (m_Input)          ImGui::MenuItem("Input",            nullptr, m_Input->OpenPtr());
                if (m_Toolbar)        ImGui::MenuItem("Toolbar",          nullptr, m_Toolbar->OpenPtr());
                ImGui::Separator();
                if (ImGui::BeginMenu("Theme")) {
                    for (const ThemeEntry& theme : Themes())
                        if (ImGui::MenuItem(theme.Name.c_str(), nullptr, theme.Name == m_ThemeName)) m_PendingTheme = &theme;
                    ImGui::EndMenu();
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }

        const ImGuiID dockspaceId = ImGui::GetID("EchelonDockSpace");

        // Build a default layout the first time — only if nothing was restored from
        // imgui.ini. Must run BEFORE DockSpace(), which itself creates the node.
        if (!m_DockLayoutInit) {
            m_DockLayoutInit = true;
            if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr)
                BuildDefaultDockLayout(dockspaceId);
        }

        ImGui::PushStyleColor(ImGuiCol_Border, g_Theme.Splitter);   // what ImGui draws them with
        ImGui::PushStyleColor(ImGuiCol_Text,   g_Theme.TabButtons);   // tab names have a colour of their own
        ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);
        ImGui::PopStyleColor(2);
        ImGui::End();
    }

    virtual void OnImGUIRender() override {
        // One prompt at a time: two modals close each other every frame and neither shows.
        if (m_OfferRecovery) {
            DrawRecoveryModal();
        } else if (m_ExitRequested) {
            // Exiting supersedes whatever else was about to replace the scene.
            if (m_PendingProjectSwitch || m_PendingRenderer || m_PendingSceneLoad) m_SaveError.clear();
            m_PendingProjectSwitch.reset();
            m_PendingRenderer.reset();
            m_PendingSceneLoad.reset();
            m_ConfirmSave = false;
            DrawExitModal();
        } else if (m_PendingProjectSwitch) {
            m_PendingRenderer.reset();
            m_PendingSceneLoad.reset();
            DrawSwitchProjectModal();
        } else if (m_PendingRenderer) {
            m_PendingSceneLoad.reset();
            DrawSwitchRendererModal();
        } else if (m_PendingSceneLoad) {
            DrawSceneLoadModal();
        } else if (m_ConfirmSave) {
            DrawConfirmSaveModal();
        }
        m_ProjectManager.DrawModals();
    }
    virtual void OnImGUIEnd()    override { FinishDockedPanels(); }

private:
    // ------------------------------------------------------------------
    // Theme
    // ------------------------------------------------------------------
    static float DisplayScale() {
        return ImGui_ImplGlfw_GetContentScaleForWindow(
            static_cast<GLFWwindow*>(Application::Get().GetWindow().GetNativeHandle()));
    }

    static ImFont* LoadFont(const char* name) {
        const fs::path file = RendererLoader::ExecutableDir() / "EditorResources/Fonts" / name;
        if (fs::exists(file)) return ImGui::GetIO().Fonts->AddFontFromFileTTF(file.string().c_str());
        ECHELON_LOG_WARN("[Editor] Font not found: {}", file.string());
        return nullptr;
    }

    // Between frames only.
    void ApplyTheme(const ThemeEntry& entry) {
        m_ThemeName  = entry.Name;
        m_ThemeScale = DisplayScale();
        g_Theme      = entry.Make();
        FitToDisplay(g_Theme, m_ThemeScale);
        ImGui::GetStyle()              = g_Theme.Style;
        ImGui::GetStyle().FontSizeBase = g_Theme.FontSize;
        ImGui::GetIO().FontDefault     = g_Theme.Classic || !m_ThemeFont ? m_ClassicFont : m_ThemeFont;
        InspectorPanel::m_BoldFont     = m_ThemeBold ? m_ThemeBold : m_ClassicBold;
        m_Ctx->ClassicIcons            = g_Theme.Classic;
    }

    // What ImGui has no setting for, drawn over the docked panels: their round corners and the line
    // under the front tab. Also gives the other tabs a quieter name; ImGui reads that next frame.
    static void FinishDockedPanels() {
        if (g_Theme.Classic) return;
        const auto& nodes = ImGui::GetCurrentContext()->DockContext.Nodes.Data;
        for (int i = 0; i < nodes.Size; ++i) {
            const auto* node = static_cast<const ImGuiDockNode*>(nodes[i].val_p);
            if (!node || !node->IsLeafNode() || !node->IsVisible || !node->VisibleWindow || !node->HostWindow) continue;

            const ImU32 quiet = ImGui::GetColorU32(g_Theme.TabQuiet);
            for (ImGuiWindow* window : node->Windows)
                if (window != node->VisibleWindow) window->DockStyle.Colors[ImGuiWindowDockStyleCol_Text] = quiet;

            if (g_Theme.TabUnderline.w > 0.0f && node->TabBar && !node->IsHiddenTabBar()) {
                const ImRect tab  = node->VisibleWindow->DC.DockTabItemRect;
                const float  inset = ImGui::GetStyle().FramePadding.x, height = std::floor(ImGui::GetFontSize() * 0.13f);
                ImDrawList*  draw = node->HostWindow->DrawList;
                draw->PushClipRect(node->TabBar->BarRect.Min, node->TabBar->BarRect.Max);
                draw->AddRectFilled(ImVec2(tab.Min.x + inset, tab.Max.y - height), ImVec2(tab.Max.x - inset, tab.Max.y),
                                    ImGui::GetColorU32(g_Theme.TabUnderline), height * 0.5f);
                draw->PopClipRect();
            }
            if (g_Theme.CardRounding > 0.0f && !ImGui::DockNodeGetRootNode(const_cast<ImGuiDockNode*>(node))->IsFloatingNode())
                RoundCorners(node->VisibleWindow->DrawList, node->Rect(), g_Theme.CardRounding, ImGui::GetColorU32(g_Theme.Gap));
        }
    }

    // Covers what is outside the round corners of a rectangle.
    static void RoundCorners(ImDrawList* draw, const ImRect& r, float radius, ImU32 color) {
        draw->PushClipRect(r.Min, r.Max);
        const ImVec2 corners[] = { r.Min, ImVec2(r.Max.x, r.Min.y), r.Max, ImVec2(r.Min.x, r.Max.y) };
        for (int i = 0; i < 4; ++i) {
            const ImVec2 centre(corners[i].x + (i == 0 || i == 3 ? radius : -radius),
                                corners[i].y + (i < 2 ? radius : -radius));
            draw->PathLineTo(corners[i]);
            draw->PathArcToFast(centre, radius, 9 + i * 3, 6 + i * 3);   // clockwise with the corner, as the fill needs
            draw->PathFillConcave(color);
        }
        draw->PopClipRect();
    }

    // Every save goes through here: callers must not quit or switch project when it fails.
    bool SaveScene() {
        m_SaveError.clear();
        auto project = Application::Get().GetProject();
        std::string materialError;
        const bool materials = m_Ctx->Materials.SaveAll(materialError);
        if (project && project->SaveScene()) {
            if (materials) {
                Recovery::Discard(m_RestoredRecovery);   // nothing left to recover
                return true;
            }
            m_SaveError = materialError;
        } else {
            m_SaveError = project ? "The scene was not saved. Couldn't write " + project->GetCurrentScenePath().string()
                                  : std::string("The scene was not saved: no project is open.");
        }
        Console::Print(LogLevel::Error, m_SaveError);
        return false;
    }

    // The scene's real file, if saving it would leave the project and that was not confirmed yet.
    static fs::path OutsideTarget() {
        auto project = Application::Get().GetProject();
        return project ? project->UnconfirmedTarget(project->GetCurrentScenePath()) : fs::path{};
    }

    // Ctrl+S and File > Save Scene.
    void RequestSave() {
        if (!OutsideTarget().empty()) m_ConfirmSave = true;
        else if (!SaveScene()) PublishEvent(ShowConsoleEvent{});
    }

    // A save button was pressed under a text that showed @p outside.
    bool ConfirmAndSave(const fs::path& outside) {
        if (!outside.empty()) Application::Get().GetProject()->ConfirmOutsideSave(outside);
        return SaveScene();
    }

    static void DrawWrapped(const std::string& text) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
    }

    void DrawConfirmSaveModal() {
        static constexpr const char* kTitle = "Save outside the project?";
        if (!ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        const fs::path outside = OutsideTarget();
        DrawWrapped("This scene's file is a link to a file outside the project:\n" + outside.string());
        ImGui::Separator();
        const bool save = ImGui::Button("Save");
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (save && !ConfirmAndSave(outside)) PublishEvent(ShowConsoleEvent{});
        if (save || cancel) {
            m_ConfirmSave = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void DrawRecoveryModal() {
        static constexpr const char* kTitle = "Restore unsaved work?";
        if (!ImGui::IsPopupOpen(kTitle)) ImGui::OpenPopup(kTitle);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
        DrawWrapped("The editor closed unexpectedly and kept a copy of the unsaved work.\n"
                    "Restoring changes no file until you save.");
        ImGui::Separator();
        const bool restore = ImGui::Button("Restore");
        ImGui::SameLine();
        const bool discard = ImGui::Button("Discard");
        if (restore) RestoreRecovery();
        if (discard) Recovery::Discard(m_OfferedRecovery);
        if (restore || discard) {
            m_OfferRecovery = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    void RestoreRecovery() {
        auto project = Application::Get().GetProject();
        if (!project) return;
        Ref<Scene> scene;
        const std::string failed = Recovery::Restore(m_OfferedRecovery, *project, m_Ctx->Materials, scene);
        if (scene) ShowScene(scene);
        if (failed.empty())
            m_RestoredRecovery = m_OfferedRecovery;
        else {
            Console::Print(LogLevel::Error, "Not restored:" + failed + ". The copies stay in " +
                                            Recovery::SetAside(m_OfferedRecovery).string());
            PublishEvent(ShowConsoleEvent{});
        }
    }

    void ShowScene(const Ref<Scene>& scene) {
        SetPlaying(false);
        m_Ctx->EditScene   = scene;
        m_Ctx->ActiveScene = scene;
        m_Ctx->Selection   = entt::null;
        m_LastViewportW = m_LastViewportH = 0;
    }

    // Inside the exit / switch prompts, which hide the Console.
    void DrawSaveError() {
        if (m_SaveError.empty()) return;
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        ImGui::TextColored(g_Theme.Problem, "%s", m_SaveError.c_str());
        ImGui::PopTextWrapPos();
    }

    // ------------------------------------------------------------------
    // Save / discard / cancel prompts
    // ------------------------------------------------------------------
    enum class Choice { None, Proceed, Cancel };

    // Proceed means the scene was saved, or the user chose to discard it.
    Choice DrawSavePrompt(const char* title, const std::string& message,
                          const char* save, const char* discard) {
        if (!ImGui::IsPopupOpen(title))
            ImGui::OpenPopup(title);

        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                                ImVec2(0.5f, 0.5f));
        Choice choice = Choice::None;
        if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(message.c_str());
            if (const std::string materials = m_Ctx->Materials.Unsaved(); !materials.empty())
                DrawWrapped("Unsaved materials: " + materials +
                            (std::string_view(title) == "Open Scene?" ? " (kept, unsaved, if you don't save)" : ""));
            const fs::path outside = OutsideTarget();
            if (!outside.empty())
                DrawWrapped(std::string("The scene's file is outside the project; '") + save + "' writes it:\n" +
                            outside.string());
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button(save) && ConfirmAndSave(outside)) choice = Choice::Proceed;
            ImGui::SameLine();
            if (ImGui::Button(discard)) {
                // Opening another scene keeps the materials in memory, so the copy stays too.
                // The user chose to lose the changes: don't bring them back at the next launch.
                if (std::string_view(title) != "Open Scene?") Recovery::Discard(m_RestoredRecovery);
                choice = Choice::Proceed;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) choice = Choice::Cancel;
            DrawSaveError();

            if (choice != Choice::None) {
                m_SaveError.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        return choice;
    }

    void DrawExitModal() {
        const Choice choice = DrawSavePrompt("Exit Echelon?", "Save changes to the scene before exiting?",
                                             "Save & Exit", "Exit without Saving");
        if (choice == Choice::None) return;
        m_ExitRequested = false;
        if (choice == Choice::Proceed) Application::Get().Close();
    }

    // Relaunches the editor into the chosen project.
    void DrawSwitchProjectModal() {
        const Choice choice = DrawSavePrompt("Switch Project?",
            "Open '" + m_PendingProjectSwitch->string() + "'?\n"
            "The editor restarts into it. Save changes to the scene first?",
            "Save & Open", "Open without Saving");
        if (choice == Choice::None) return;
        // Absolute: the relaunched editor resolves relative paths against its CWD.
        if (choice == Choice::Proceed)
            Application::Get().RequestRelaunch({ fs::absolute(*m_PendingProjectSwitch).string() });
        m_PendingProjectSwitch.reset();
    }

    // Stores the renderer in the project, then restarts: a run has one renderer.
    void DrawSwitchRendererModal() {
        const Choice choice = DrawSavePrompt("Switch Renderer?",
            "Use renderer '" + *m_PendingRenderer + "' for this project?\n"
            "The editor restarts. Save changes to the scene first?",
            "Save & Restart", "Restart without Saving");
        if (choice == Choice::None) return;
        auto project = Application::Get().GetProject();
        if (choice == Choice::Proceed && project) {
            if (project->SetRenderer(*m_PendingRenderer))
                Application::Get().RequestRelaunch({ project->GetProjectFilePath().string() });
            else {
                Console::Print(LogLevel::Error, "The renderer was not changed. Couldn't update " +
                                                project->GetProjectFilePath().string());
                PublishEvent(ShowConsoleEvent{});
            }
        }
        m_PendingRenderer.reset();
    }

    // Edits are not tracked, so this asks every time, like the exit and switch prompts.
    void DrawSceneLoadModal() {
        const Choice choice = DrawSavePrompt("Open Scene?",
            "Open '" + *m_PendingSceneLoad + "'?\nSave changes to the current scene first?",
            "Save & Open", "Open without Saving");
        if (choice == Choice::None) return;
        if (choice == Choice::Proceed) OnLoadScene(*m_PendingSceneLoad);
        m_PendingSceneLoad.reset();
    }

    bool PromptPending() const {
        return m_OfferRecovery || m_ConfirmSave || m_ExitRequested || m_PendingProjectSwitch || m_PendingRenderer
            || m_PendingSceneLoad;
    }

    // ------------------------------------------------------------------
    // Transport (bus command handler)
    // ------------------------------------------------------------------
    void OnCommand(EditorAction action) {
        switch (action) {
            case EditorAction::Play:    SetPlaying(true);            break;
            case EditorAction::Stop:    SetPlaying(false);           break;
            case EditorAction::Pause:   SetPaused(true);             break;
            case EditorAction::Resume:  SetPaused(false);            break;
            case EditorAction::Restart: SetPlaying(false); SetPlaying(true); break;
            case EditorAction::Step:    m_Runtime.Step();            break;
        }
    }

    void OnLoadScene(const std::string& path) {
        if (m_Ctx->IsPlaying) return;
        auto project = Application::Get().GetProject();
        if (!project) return;
        auto scene = project->OpenScene(path);
        if (!scene) {
            ECHELON_LOG_WARN("[Editor] Failed to load dropped scene: {}", path);
            return;
        }
        ShowScene(scene);
    }

    void OnSpawnMesh(const std::string& meshSource) {
        if (!m_Ctx->EditScene || m_Ctx->IsPlaying) return;

        // Derive a display name: last path component without extension.
        std::string stem = meshSource;
        const auto slash = stem.find_last_of("/\\");
        if (slash != std::string::npos) stem = stem.substr(slash + 1);
        const auto dot = stem.rfind('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        if (stem.empty()) stem = "Mesh";

        Entity e = m_Ctx->EditScene->AddEntity(stem);
        e.AddComponent<MeshComponent>().MeshSource = meshSource;
        auto& mat = e.AddComponent<MaterialComponent>();

        // Auto-detect a .ehmaterial with the same base name adjacent to the mesh file.
        if (auto project = Application::Get().GetProject()) {
            const std::string dir   = [&] {
                const auto s = meshSource.find_last_of("/\\");
                return s != std::string::npos ? meshSource.substr(0, s + 1) : std::string();
            }();
            const std::string guess = dir + stem + ".ehmaterial";
            const fs::path absGuess = project->GetRootDirectory() / "Assets" / guess;
            if (std::filesystem::exists(absGuess))
                mat.MaterialSource = guess;
        }
        if (mat.MaterialSource.empty()) mat.MaterialSource = "DefaultMaterial";   // empty would draw pink

        const entt::entity handle = static_cast<entt::entity>(e);
        m_Ctx->Selection = handle;
        PublishEvent(EntitySelectedEvent{ handle });
    }

    // Before ImGui's frame: keys and the cursor that are the game's must not also drive the UI.
    void SyncImGuiWithScripts(bool gameHasKeys) {
        const CursorMode cursor = m_Runtime.GetCursorMode();
        m_Ctx->CursorLocked = cursor == CursorMode::Locked;
        ImGuiConfigFlags& flags = ImGui::GetIO().ConfigFlags;
        const auto set = [&flags](int flag, bool on) { flags = on ? flags | flag : flags & ~flag; };
        set(ImGuiConfigFlags_NavEnableKeyboard, !gameHasKeys && !m_Ctx->BindingInput);
        set(ImGuiConfigFlags_NoMouseCursorChange, cursor != CursorMode::Normal);
        set(ImGuiConfigFlags_NoMouse, m_Ctx->CursorLocked);
    }

    // Play runs on a deep copy so play-time changes are discarded on Stop.
    void SetPlaying(bool play) {
        if (play == m_Ctx->IsPlaying) return;
        m_Ctx->IsPaused  = false;
        m_Ctx->Selection = entt::null;   // handles are registry-specific
        if (play) {
            m_Ctx->RuntimeScene = Scene::Copy(m_Ctx->EditScene);
            m_Ctx->ActiveScene  = m_Ctx->RuntimeScene ? m_Ctx->RuntimeScene : m_Ctx->EditScene;
            m_Runtime.Start(m_Ctx->RuntimeScene);
        } else {
            m_Runtime.Stop();   // first: the scene it runs and the materials are about to go back
            m_Ctx->ActiveScene  = m_Ctx->EditScene;   // restore authoritative scene
            m_Ctx->RuntimeScene = nullptr;            // discard play-time changes
            m_Ctx->Materials.EndPlay();               // materials are shared, not copied with the scene
        }
        m_Ctx->IsPlaying = play;
        m_LastViewportW = m_LastViewportH = 0;   // force camera resync for new registry
        PublishEvent(PlayStateChangedEvent{ m_Ctx->IsPlaying, m_Ctx->IsPaused });
    }

    void SetPaused(bool paused) {
        if (!m_Ctx->IsPlaying) return;
        m_Ctx->IsPaused = paused;
        m_Runtime.SetPaused(paused);
        PublishEvent(PlayStateChangedEvent{ m_Ctx->IsPlaying, m_Ctx->IsPaused });
    }

    // ------------------------------------------------------------------
    // Per-frame camera + render
    // ------------------------------------------------------------------
    void UpdateEditorCamera(float deltaTime) {
        deltaTime = std::min(deltaTime, SceneRuntime::kMaxDelta);   // no jump after a long frame
        float dx = m_MouseDeltaX;
        float dy = m_MouseDeltaY;
        m_MouseDeltaX = 0.0f;
        m_MouseDeltaY = 0.0f;

        if (m_Ctx->CameraActive()) {
            auto& cam = m_Ctx->EditorCamera;
            const float panSpeed = 0.015f * (Input::IsKeyPressed(Key::LeftShift) ? 4.0f : 1.0f);

            if (Input::IsMouseButtonPressed(Mouse::ButtonLeft)) {
                m_Ctx->EditorRot.y -= dx * m_Ctx->LookSensitivity;
                m_Ctx->EditorRot.x -= dy * m_Ctx->LookSensitivity;
                m_Ctx->EditorRot.x  = glm::clamp(m_Ctx->EditorRot.x, -89.0f, 89.0f);
                cam.SetRotation(m_Ctx->EditorRot);
            }
            if (Input::IsMouseButtonPressed(Mouse::ButtonMiddle)) {
                m_Ctx->EditorPos -= cam.GetRight() * dx * panSpeed;
                m_Ctx->EditorPos += cam.GetUp()    * dy * panSpeed;
            }
            if (m_ScrollDelta != 0.0f)
                m_Ctx->EditorPos += cam.GetForward() * m_ScrollDelta * m_Ctx->MoveSpeed * 0.35f;

            const float speed = m_Ctx->MoveSpeed * (Input::IsKeyPressed(Key::LeftShift) ? 4.0f : 1.0f);
            glm::vec3 move(0.0f);
            if (!ImGui::GetIO().WantTextInput) {   // free-cam stays on while typing in a panel
                if (Input::IsKeyPressed(Key::W)) move += cam.GetForward();
                if (Input::IsKeyPressed(Key::S)) move -= cam.GetForward();
                if (Input::IsKeyPressed(Key::A)) move -= cam.GetRight();
                if (Input::IsKeyPressed(Key::D)) move += cam.GetRight();
                if (Input::IsKeyPressed(Key::E)) move.y += 1.0f;
                if (Input::IsKeyPressed(Key::Q)) move.y -= 1.0f;
            }
            if (glm::length(move) > 0.001f)
                m_Ctx->EditorPos += glm::normalize(move) * speed * deltaTime;
        }
        m_ScrollDelta = 0.0f;
        m_Ctx->EditorCamera.SetPosition(m_Ctx->EditorPos);
    }

    void RenderScene() {
        ECHELON_PROFILE_SCOPE("Rendering Loop");
        RenderView view;
        view.ClearColor = { 0.1f, 0.1f, 0.12f, 1.0f };
        bool hasCamera = !m_Ctx->IsPlaying;   // edit mode always has the editor camera

        if (m_Ctx->IsPlaying) {
            hasCamera = GetPrimaryCameraView(*m_Ctx->ActiveScene, view);
        } else {
            view.View       = m_Ctx->EditorCamera.GetViewMatrix();
            view.Projection = m_Ctx->EditorCamera.GetProjectionMatrix();
        }

        // Playing a scene with no Primary camera: nothing to render (viewport draws black).
        m_Ctx->NoSceneCamera = !hasCamera;
        m_Ctx->ViewValid     = hasCamera;
        if (!hasCamera) return;
        m_Ctx->View       = view.View;        // the handles are drawn with the same ones
        m_Ctx->Projection = view.Projection;

        Renderer::Get().Render(m_Ctx->ActiveScene, view);
    }

    // Resize the render target + cameras to the Viewport panel size (from last frame).
    void SyncViewportSize() {
        const uint32_t w = static_cast<uint32_t>(m_Ctx->ViewportSize.x);
        const uint32_t h = static_cast<uint32_t>(m_Ctx->ViewportSize.y);
        if (w == 0 || h == 0 || (w == m_LastViewportW && h == m_LastViewportH))
            return;

        m_LastViewportW = w;
        m_LastViewportH = h;

        Renderer::Get().OnResize(w, h);
        m_Ctx->EditorCamera.SetViewportSize(w, h);

        if (m_Ctx->ActiveScene)
            SetSceneViewportSize(*m_Ctx->ActiveScene, w, h);
    }

    // One-time default dock layout: Hierarchy left, Inspector/Stats right, Viewport center.
    void BuildDefaultDockLayout(ImGuiID dockspaceId) {
        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->WorkSize);

        ImGuiID center = dockspaceId;
        ImGuiID left   = ImGui::DockBuilderSplitNode(center, ImGuiDir_Left,  0.18f, nullptr, &center);
        ImGuiID right  = ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.24f, nullptr, &center);
        ImGuiID bottom = ImGui::DockBuilderSplitNode(center, ImGuiDir_Down,  0.28f, nullptr, &center);
        ImGuiID rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.5f, nullptr, &right);

        ImGui::DockBuilderDockWindow("Hierarchy",       left);
        ImGui::DockBuilderDockWindow("Inspector",       right);
        ImGui::DockBuilderDockWindow("Stats",           rightBottom);
        ImGui::DockBuilderDockWindow("Content Browser", bottom);
        ImGui::DockBuilderDockWindow("Viewport",        center);
        // Toolbar is intentionally left floating (on top); the user can dock it.
        ImGui::DockBuilderFinish(dockspaceId);
    }

    // Load a PNG from disk and upload it to the GPU as a TextureAsset.
    static Ref<TextureAsset> LoadIcon(const char* path) {
        int w, h, ch;
        stbi_set_flip_vertically_on_load(0);   // the texture importer leaves it on
        const std::string file = (RendererLoader::ExecutableDir() / path).string();
        unsigned char* data = stbi_load(file.c_str(), &w, &h, &ch, 4);
        if (!data) {
            ECHELON_LOG_WARN("[Editor] Icon not found: {}", file);
            return nullptr;
        }
        std::vector<uint8_t> pixels(data, data + w * h * 4);
        stbi_image_free(data);
        auto asset = CreateRef<TextureAsset>();
        asset->SetData(std::move(pixels), static_cast<uint32_t>(w), static_cast<uint32_t>(h),
                       TextureFormat::RGBA8_UNORM, false);
        asset->UploadGPU(*GraphicsAPI::GetDevice());
        return asset;
    }

    static void LoadIconSet(EditorIcons& icons, const char* folder, const char* suffix) {
        auto p = [&](const char* name) {
            return std::string("EditorResources/Icons/") + folder + name + suffix + ".png";
        };
        icons.Play    = LoadIcon(p("play")   .c_str());
        icons.Pause   = LoadIcon(p("pause")  .c_str());
        icons.Stop    = LoadIcon(p("stop")   .c_str());
        icons.Restart = LoadIcon(p("restart").c_str());
        icons.Step    = LoadIcon(p("step")   .c_str());
    }

    Ref<EditorContext> m_Ctx;
    ScriptRuntime      m_Runtime;   // runs the play copy

    // Panels (owned via the layer stack; kept here for the View menu toggles).
    Ref<ToolbarPanel>        m_Toolbar;
    Ref<ViewportPanel>       m_Viewport;
    Ref<HierarchyPanel>      m_Hierarchy;
    Ref<InspectorPanel>      m_Inspector;
    Ref<StatsPanel>          m_Stats;
    Ref<ContentBrowserPanel> m_ContentBrowser;
    Ref<ConsolePanel>        m_Console;
    Ref<InputPanel>          m_Input;

    // Bus subscriptions (RAII).
    ScopedSubscription m_CmdSub;
    ScopedSubscription m_SelSub;
    ScopedSubscription m_SceneLoadSub;
    ScopedSubscription m_MeshSpawnSub;
    ScopedSubscription m_ProjectSwitchSub;
    ScopedSubscription m_RendererSwitchSub;

    // File > New / Open / Open Recent; a chosen project lands in m_PendingProjectSwitch.
    ProjectManager          m_ProjectManager;
    std::optional<fs::path> m_PendingProjectSwitch;
    std::optional<std::string> m_PendingSceneLoad;   // dropped scene awaiting the prompt
    std::optional<std::string> m_PendingRenderer;    // picked in File > Renderer, awaiting the prompt

    // Input accumulation (OnEvent → OnUpdate).
    float m_LastMouseX  = 0.0f;
    float m_LastMouseY  = 0.0f;
    float m_MouseDeltaX = 0.0f;
    float m_MouseDeltaY = 0.0f;
    float m_ScrollDelta = 0.0f;
    bool  m_GameHasInput = false;   // Play, running, and the viewport has the keyboard

    // Viewport resize tracking.
    uint32_t m_LastViewportW = 0;
    uint32_t m_LastViewportH = 0;
    bool     m_DockLayoutInit = false;
    std::string m_LayoutFile;   // ImGui keeps a pointer to it

    // Look (View > Theme).
    ImFont*           m_ClassicFont  = nullptr;
    ImFont*           m_ClassicBold  = nullptr;
    ImFont*           m_ThemeFont    = nullptr;   // all themes but Classic
    ImFont*           m_ThemeBold    = nullptr;
    const ThemeEntry* m_PendingTheme = nullptr;   // picked in the menu, applied before the next frame
    std::string       m_ThemeName;
    float             m_ThemeScale = 0.0f;        // the display's scale it was applied for

    // Exit-confirmation modal state (set by the menu "Exit" or a window-close veto).
    bool     m_ExitRequested = false;
    bool     m_ConfirmSave   = false;   // Ctrl+S on a scene file outside the project awaits an answer
    fs::path m_OwnRecovery;             // where this editor writes if it crashes
    fs::path m_OfferedRecovery;         // a crashed editor's, found at startup
    fs::path m_RestoredRecovery;        // the one taken over: removed once saved or given up
    bool     m_OfferRecovery = false;   // found at startup, not answered yet
    std::string m_SaveError;   // last failed save, shown in the exit / switch prompts
};
