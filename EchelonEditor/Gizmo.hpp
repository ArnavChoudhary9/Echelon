#pragma once

/**
 * @file Gizmo.hpp
 * @brief Move, rotate and scale handles (ImGuizmo) over the viewport picture, and their button strip.
 *        Editor only, drawn with ImGui: the engine and the renderers know nothing of it.
 */

#include "EditorContext.hpp"

#include "imgui.h"
#include "imgui_internal.h"   // the hovered window, for a drag that leaves the viewport
#include "ImGuizmo.h"

#include <glm/gtc/type_ptr.hpp>

class Gizmo {
public:
    /** @brief The mouse is on a handle or dragging one: a click is not a pick, and the window stays. */
    bool Hot() const { return m_Hot; }

    /** @brief The handles of the selected entity, over the picture at @p pos. Call every frame. */
    void Draw(EditorContext& ctx, const ImVec2& pos, const ImVec2& size) {
        const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (m_Cancelled && !mouseDown) {
            m_Cancelled = false;
            ImGuizmo::Enable(true);
        }

        entt::registry* reg = nullptr;
        if (ctx.ActiveScene) reg = ctx.ActiveScene->GetEntityRegistry().lock().get();
        const entt::entity e = ctx.Selection;

        // Stop, a script or a click elsewhere can take the dragged entity away: never write it into another.
        if (m_Dragging && (m_Scene != ctx.ActiveScene || e != m_Entity)) Drop();

        m_Hot = false;
        if (!reg || !ctx.ViewValid || (ctx.IsPlaying && !ctx.IsPaused) || ctx.CameraDriven() ||
            ImGui::GetTopMostPopupModal() ||   // ImGuizmo would take a press behind a dialog
            size.x <= 0.0f || size.y <= 0.0f || !reg->valid(e) || !reg->all_of<TransformComponent>(e))
            return Drop();
        // Paused, the view is the game's camera: its own handles would move the view under the drag.
        if (ctx.IsPaused && Carries(*reg, e, PrimaryCamera(*reg))) return Drop();

        TransformComponent& tc = reg->get<TransformComponent>(e);
        const entt::entity parent = ParentOf(*reg, e);
        const glm::mat4 parentWorld = ComputeWorldTransform(*reg, parent);
        if (!CanHaveHandles(parentWorld, tc)) return Drop();
        glm::mat4 world = parentWorld * ComposeLocalTransform(tc);

        const bool ortho = ctx.Projection[3][3] == 1.0f;
        if (!ortho && (ctx.View * world[3]).z > -0.01f) return Drop();   // behind the camera

        const GizmoSettings& settings = ctx.Gizmo;
        if (m_Dragging && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
            tc = m_Start;
            world = m_StartWorld;
            Drop();
            if (mouseDown) {   // ignore the mouse until it is released
                m_Cancelled = true;
                ImGuizmo::Enable(false);
            }
        }

        ImGuizmo::SetDrawlist();
        ImGuizmo::SetRect(pos.x, pos.y, size.x, size.y);
        ImGuizmo::SetOrthographic(ortho);
        // Otherwise the drag stands still while the mouse is over another panel.
        ImGuizmo::SetAlternativeWindow(m_Dragging ? ImGui::GetCurrentContext()->HoveredWindow : nullptr);

        const GizmoMode mode = m_Dragging ? m_Mode : settings.Mode;
        const ImGuizmo::OPERATION operation = mode == GizmoMode::Move   ? ImGuizmo::TRANSLATE
                                            : mode == GizmoMode::Rotate ? ImGuizmo::ROTATE : ImGuizmo::SCALE;
        const float step = mode == GizmoMode::Move   ? settings.MoveStep
                         : mode == GizmoMode::Rotate ? settings.RotateStep : settings.ScaleStep;
        const float snap[3] = { step, step, step };
        const bool snapping = settings.Snap || ImGui::GetIO().KeyCtrl;

        const TransformComponent before = tc;
        const glm::mat4 beforeWorld = world;
        // ImGuizmo turns a mirrored frame against the mouse, so it is shown an unmirrored one.
        const float flip = mode == GizmoMode::Rotate && glm::determinant(glm::mat3(world)) < 0.0f ? -1.0f : 1.0f;
        world[0] *= flip;
        glm::mat4 view = ctx.View, projection = ctx.Projection;
        HandleCamera(view, projection, glm::vec3(world[3]));
        if (!m_Dragging) {   // kept for the drag, or its axis could vanish on the way
            const glm::bvec3 into = mode == GizmoMode::Rotate ? glm::bvec3(false)
                : AxesIntoScreen(ctx.View, ctx.Projection, world, settings.Local || mode == GizmoMode::Scale);
            ImGuizmo::SetAxisMask(into.x, into.y, into.z);
        }
        const bool changed = ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(projection), operation,
                                                  settings.Local ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                                                  glm::value_ptr(world), nullptr, snapping ? snap : nullptr);
        world[0] *= flip;
        if (!m_Dragging && ImGuizmo::IsUsing()) {
            m_Dragging   = true;
            m_Mode       = mode;
            m_Scene      = ctx.ActiveScene;
            m_Entity     = e;
            m_Start      = before;
            m_StartWorld = beforeWorld;
        }
        // A click writes nothing: ImGuizmo can throw or flatten an entity on one. Rotation adds up frame by
        // frame, so it takes every change; move and scale are counted from the press.
        const bool moved = m_Mode == GizmoMode::Rotate ? changed : ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left);
        // No mouse position (focus lost, pointer out of the window) would be read as a huge move, or NaN.
        if (m_Dragging && moved && ImGui::IsMousePosValid()) ApplyHandle(m_Mode, parentWorld, world, m_Start, m_StartWorld, tc);

        m_Hot = ImGuizmo::IsUsing() || (!m_Cancelled && ImGuizmo::IsOver(operation));
        // Released over another panel, ImGuizmo does not hear of it.
        if (!mouseDown) Drop();
    }

    /** @brief The button strip in the picture's top-left corner; true while the mouse is on it. */
    static bool DrawStrip(EditorContext& ctx, const ImVec2& pos) {
        if (ctx.IsPlaying && !ctx.IsPaused) return false;
        GizmoSettings& s = ctx.Gizmo;
        bool save = false;
        const auto button = [](const char* label, bool on, const char* tip) {
            if (on) {
                for (const ImGuiCol col : { ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive })
                    ImGui::PushStyleColor(col, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
            }
            const bool pressed = ImGui::Button(label);
            if (on) ImGui::PopStyleColor(4);
            ImGui::SetItemTooltip("%s", tip);
            ImGui::SameLine(0.0f, 2.0f);
            return pressed;
        };

        const float pad = ImGui::GetStyle().FramePadding.y + 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(pos.x + pad, pos.y + pad));
        ImGui::BeginGroup();
        if (button("Move", s.Mode == GizmoMode::Move, "Move (G)")) s.Mode = GizmoMode::Move;
        if (button("Rotate", s.Mode == GizmoMode::Rotate, "Rotate (R)")) s.Mode = GizmoMode::Rotate;
        if (button("Scale", s.Mode == GizmoMode::Scale, "Scale (S)")) s.Mode = GizmoMode::Scale;
        ImGui::SameLine(0.0f, 8.0f);
        const bool scaling = s.Mode == GizmoMode::Scale;
        ImGui::BeginDisabled(scaling);
        if (button(s.Local || scaling ? "Local###Axes" : "World###Axes", false, "Which way the axes point")) {
            s.Local = !s.Local;
            save = true;
        }
        ImGui::EndDisabled();
        if (button("Snap", s.Snap, "Move in steps (or hold Ctrl)")) {
            s.Snap = !s.Snap;
            save = true;
        }
        if (button("...", false, "Snap steps")) ImGui::OpenPopup("SnapSteps");
        ImGui::SameLine(0.0f, 8.0f);
        if (button("Icons", s.Icons, "Show light and camera icons and shapes")) {
            s.Icons = !s.Icons;
            save = true;
        }
        ImGui::NewLine();
        ImGui::EndGroup();
        const bool hovered = ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(),
            ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y + ImGui::GetFrameHeight()));

        if (ImGui::BeginPopup("SnapSteps")) {
            const auto step = [&save](const char* label, float& value, const char* format) {
                const float before = value;
                ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
                ImGui::InputFloat(label, &value, 0.0f, 0.0f, format);
                if (!(value > 0.0f) || !std::isfinite(value)) value = before;
                save |= ImGui::IsItemDeactivatedAfterEdit();
            };
            step("Move (units)", s.MoveStep, "%g");
            step("Rotate (degrees)", s.RotateStep, "%g");
            step("Scale", s.ScaleStep, "%g");
            ImGui::EndPopup();
        }
        if (save) s.Save(ctx.GizmoFile);
        return hovered;
    }

private:
    // End the drag, leaving the transform as it is; ImGuizmo lets go too.
    void Drop() {
        if (!m_Dragging) return;
        m_Dragging = false;
        m_Scene = nullptr;
        ImGuizmo::Enable(false);
        ImGuizmo::Enable(true);
    }

    bool               m_Hot       = false;
    bool               m_Dragging  = false;
    bool               m_Cancelled = false;
    GizmoMode          m_Mode      = GizmoMode::Move;
    Ref<Scene>         m_Scene;
    entt::entity       m_Entity{ entt::null };
    TransformComponent m_Start;
    glm::mat4          m_StartWorld{ 1.0f };
};
