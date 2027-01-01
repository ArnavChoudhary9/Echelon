#pragma once

/**
 * @file EditorContext.hpp
 * @brief Shared editor state + the message types panels exchange over the EventBus.
 *
 * Architecture: each editor panel is an independent Overlay on the layer stack
 * (see Panel.hpp). Panels never reference each other directly. Instead:
 *   - Shared STATE (active scene, selection, editor camera, viewport metrics,
 *     play flags, toolbar icons) lives here in one EditorContext, owned by the
 *     EditorLayer coordinator and read by panels each frame (immediate-mode idiom).
 *   - Discrete SIGNALS / COMMANDS flow through the core EventBus as the message
 *     structs below (EntitySelectedEvent, EditorCommandEvent, PlayStateChangedEvent).
 *
 * Example: HierarchyPanel publishes EntitySelectedEvent on click; EditorLayer
 * subscribes and writes ctx->Selection; InspectorPanel reads ctx->Selection.
 */

#include "imgui.h"
#include "Echelon/Echelon.hpp"
#include "MaterialEdits.hpp"
#include "Echelon/Asset/Texture/TextureAsset.hpp"
#include "FileKind.hpp"
#include "GizmoLogic.hpp"

struct ImFont;  // forward-declare so EditorContext can hold ImFont* without pulling imgui.h

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <cstdint>

using namespace Echelon;

// ------------------------------------------------------------------
// EventBus message types (any-type pub/sub; no base class required)
// ------------------------------------------------------------------

// A menu, picker or dialog is open (the project manager's dialogs are popups too).
inline bool AnyPopupOpen() { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); }

// Drag and drop payload of a Hierarchy row: its entt::entity.
inline constexpr const char* kEntityPayload = "ECHELON_ENTITY";

// Selection changed. Entity == entt::null means "deselect".
struct EntitySelectedEvent {
    entt::entity Entity{ entt::null };
};

// Play-mode transport commands, emitted by the toolbar (and Stats panel) and
// executed by the EditorLayer coordinator. Keeps the UI decoupled from play logic.
enum class EditorAction { Play, Pause, Resume, Stop, Restart, Step };
struct EditorCommandEvent {
    EditorAction Action;
};

// Broadcast by the coordinator after a transport change so any panel can react.
struct PlayStateChangedEvent {
    bool Playing;
    bool Paused;
};

// Emitted by ViewportPanel when a scene asset is dropped onto the viewport.
struct SceneLoadRequestedEvent {
    std::string Path;   // project-relative path (e.g. "Scenes/MyScene.ehscene")
};

// Emitted by ViewportPanel when a mesh asset is dropped onto the viewport.
struct MeshSpawnRequestedEvent {
    std::string MeshSource;  // built-in name ("Sphere") or project-relative path
};

// Emitted by the project manager (New / Open / Open Recent). The EditorLayer asks to
// save the scene, then relaunches the editor into the project (folder or .ehproj).
struct ProjectSwitchRequestedEvent {
    fs::path Project;
};

// Emitted by the File > Renderer menu. The EditorLayer asks to save the scene, stores the
// name in the project and relaunches the editor.
struct RendererSwitchRequestedEvent {
    std::string Renderer;
};

// Open the Input panel (double-click on Assets/Input.ehinput).
struct ShowInputEvent {};

// Bring the Console tab to the front (published when an action the user started fails).
struct ShowConsoleEvent {};

// ------------------------------------------------------------------
// Toolbar icon sets (dark = white icons, light = black icons)
// ------------------------------------------------------------------
struct EditorIcons {
    Ref<TextureAsset> Play, Pause, Stop, Restart, Step;
};

// ------------------------------------------------------------------
// Shared editor state — single source of truth, read by all panels
// ------------------------------------------------------------------
struct EditorContext {
    // Scenes
    Ref<Scene> ActiveScene;    // edit scene, or the play-mode copy
    Ref<Scene> EditScene;      // authoritative scene — never mutated during play
    Ref<Scene> RuntimeScene;   // throwaway deep copy used while playing

    // Play / edit transport
    bool IsPlaying    = false;
    bool IsPaused     = false;
    bool NoSceneCamera = false; // playing with no Primary camera → viewport shows black

    // Materials changed in the Inspector, saved together with the scene
    MaterialEdits Materials;

    // Selection (registry-specific handle into ActiveScene)
    entt::entity Selection{ entt::null };

    // Editor camera (not part of the scene ECS)
    Camera    EditorCamera;
    glm::vec3 EditorPos{ 0.0f, 14.0f, 10.0f };
    glm::vec3 EditorRot{ -52.0f, 0.0f, 0.0f };   // pitch, yaw, roll (degrees)
    float     MoveSpeed       = 10.0f;
    float     LookSensitivity = 0.08f;
    bool      FreeCam         = false;           // control camera without holding Alt
    bool      BindingInput    = false;           // the Input panel waits for a key: it moves and triggers nothing

    // Viewport handles. The file is where their settings are remembered; empty: nowhere.
    GizmoSettings Gizmo;
    fs::path      GizmoFile;

    // What the picture was rendered with; not valid when nothing was
    glm::mat4 View{ 1.0f };
    glm::mat4 Projection{ 1.0f };
    bool      ViewValid = false;

    // Viewport metrics (written by ViewportPanel, consumed by EditorLayer)
    glm::vec2 ViewportSize{ 0.0f, 0.0f };
    glm::vec2 ViewportOrigin{ 0.0f, 0.0f };   // the picture's top-left, in window coordinates
    bool      ViewportFocused = false;
    bool      ViewportClicked = false;   // while playing: takes a released cursor back
    bool      CursorLocked    = false;   // by a script
    bool      ViewportHovered = false;

    // Dock node of the Content Browser (ImGuiID), so the Console can dock beside it
    unsigned int ContentBrowserDockId = 0;

    // A Console text field (command line or search) has the keyboard; written by ConsolePanel
    bool ConsoleInputActive = false;

    // Frame timing (for the Stats panel)
    float LastDeltaTime = 0.0f;

    // Toolbar icons
    EditorIcons DarkIcons;
    EditorIcons LightIcons;

    // Content-browser icons (loaded once, shared across frames)
    Ref<TextureAsset> DirIcon;
    Ref<TextureAsset> FileIcon;

    // The flat icon set: white transport icons to be tinted, and one icon per FileKind.
    EditorIcons FlatIcons;
    std::array<Ref<TextureAsset>, kFileKinds.size()> FileIcons;
    std::array<Ref<TextureAsset>, 4> ViewportIcons;   // sun, point, spot (as LightType), camera
    std::array<Ref<TextureAsset>, 4> LogIcons;   // debug (and trace), info, warning, error (and fatal); white, tinted
    bool ClassicIcons = false;   // use the old sets above instead

    // The camera is driven whenever Alt is held (momentary) or free-cam is on.
    bool CameraActive() const {
        return !BindingInput && (FreeCam || Input::IsKeyPressed(Key::LeftAlt));
    }

    // Play, not paused: the picture is the game's, without handles or icons.
    bool GameRunning() const { return IsPlaying && !IsPaused; }

    // Only the edit view's camera is driven: Play looks through the scene's.
    bool CameraDriven() const { return !IsPlaying && CameraActive(); }
};
