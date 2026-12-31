#pragma once

/**
 * @file ViewportPanel.hpp
 * @brief The scene viewport: presents the renderer's output and handles click-picking.
 *
 * Uses a custom OnImGUIRender (zero window padding + a full-panel image) rather
 * than the default Panel window. Writes viewport focus/hover/size into the shared
 * EditorContext (the coordinator reads them next frame to drive the camera and
 * resize the render target). Over the picture: the light and camera icons and shapes
 * (SceneIcons.hpp), the move/rotate/scale handles and their button strip (Gizmo.hpp).
 * A click that neither a handle nor the strip takes, with the camera not being driven,
 * selects the icon under it, else asks the renderer what is there.
 */

#include "Echelon/ImGui/Panel.hpp"
#include "EditorContext.hpp"
#include "Theme.hpp"
#include "Gizmo.hpp"
#include "SceneIcons.hpp"

#include <entt/entt.hpp>
#include <algorithm>
#include <cstdint>
#include <string>

class ViewportPanel : public Panel {
public:
    explicit ViewportPanel(Ref<EditorContext> ctx)
        : Panel("Viewport"), m_Ctx(std::move(ctx)) {}

    void OnImGUIRender() override {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        // A floating window would follow a handle being dragged: the picture is not an item that holds the mouse.
        ImGui::Begin("Viewport", nullptr, m_Gizmo.Hot() ? ImGuiWindowFlags_NoMove : 0);

        // ImGui ignores a locked mouse, so a click would otherwise take focus from here.
        if (m_Ctx->CursorLocked && !AnyPopupOpen()) ImGui::SetWindowFocus();
        m_Ctx->ViewportFocused = ImGui::IsWindowFocused();
        m_Ctx->ViewportHovered = ImGui::IsWindowHovered();

        if (m_Ctx->IsPlaying && m_Ctx->ViewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            m_Ctx->ViewportClicked = true;

        // Negative when the panel is shorter than its tab bar.
        const ImVec2 region = ImGui::GetContentRegionAvail();
        const ImVec2 avail(std::max(region.x, 0.0f), std::max(region.y, 0.0f));
        m_Ctx->ViewportSize = { avail.x, avail.y };
        const ImVec2 origin = ImGui::GetCursorScreenPos(), window = ImGui::GetMainViewport()->Pos;
        m_Ctx->ViewportOrigin = { origin.x - window.x, origin.y - window.y };

        const Ref<Texture> tex = Renderer::Get().GetOutput();
        if (m_Ctx->NoSceneCamera) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + avail.x, p.y + avail.y), IM_COL32(0, 0, 0, 255));
            DrawMessage(p, avail, "No primary camera in scene");
            ImGui::Dummy(avail);
            m_Gizmo.Draw(*m_Ctx, p, avail);   // no view, so nothing: a drag ends here
        } else if (tex && avail.x > 0.0f && avail.y > 0.0f) {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            // GL textures have their origin at the bottom-left, so flip V.
            ImGui::Image(static_cast<ImTextureID>(tex->GetNativeHandle()),
                         avail, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));

            if (const std::string& problem = Renderer::Get().GetProblem(); !problem.empty())
                DrawMessage(p, avail, "No renderer loaded\n" + problem);

            // Drop scene/mesh assets onto the viewport.
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("DND_SCENE"))
                    PublishEvent(SceneLoadRequestedEvent{
                        std::string(static_cast<const char*>(p->Data)) });
                if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("DND_MESH"))
                    PublishEvent(MeshSpawnRequestedEvent{
                        std::string(static_cast<const char*>(p->Data)) });
                ImGui::EndDragDropTarget();
            }

            const bool   hovered = ImGui::IsItemHovered();
            const ImVec2 rmin = ImGui::GetItemRectMin(), rsz = ImGui::GetItemRectSize();

            // A click goes to a handle, then the strip, then an icon, then the entity under the cursor.
            const entt::entity icon = m_Icons.Draw(*m_Ctx, rmin, rsz);   // first: handles go on top
            m_Gizmo.Draw(*m_Ctx, rmin, rsz);
            const bool onStrip = Gizmo::DrawStrip(*m_Ctx, rmin);

            if (!m_Ctx->CameraDriven() && !m_Gizmo.Hot() && !onStrip
                && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const float localX = ImGui::GetMousePos().x - rmin.x;
                const float localY = ImGui::GetMousePos().y - rmin.y;
                if (rsz.x > 0.0f && rsz.y > 0.0f &&
                    localX >= 0.0f && localY >= 0.0f && localX < rsz.x && localY < rsz.y) {
                    const uint32_t gx = static_cast<uint32_t>(localX);
                    // Pick counts rows from the bottom, ImGui from the top.
                    const uint32_t gy = static_cast<uint32_t>(rsz.y - 1.0f - localY);
                    if (icon != entt::null) PublishEvent(EntitySelectedEvent{ icon });
                    else PickEntityAt(gx, gy);
                }
            }
        } else {
            ImGui::TextUnformatted("No viewport texture");
        }

        ImGui::End();
        ImGui::PopStyleVar();
    }

private:
    // Centred over the panel and wrapped to its width. Not an ImGui item, so the picture under it stays the last one.
    static void DrawMessage(const ImVec2& pos, const ImVec2& size, const std::string& text) {
        const float  wrap = std::max(size.x - 2.0f * ImGui::GetFontSize(), 1.0f);
        const ImVec2 ts   = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
            ImVec2(pos.x + (size.x - ts.x) * 0.5f, pos.y + std::max((size.y - ts.y) * 0.5f, 0.0f)),
            ImGui::GetColorU32(g_Theme.Message), text.c_str(), nullptr, wrap);
    }

    // Select what the picture shows there; keep the selection when the renderer cannot tell.
    void PickEntityAt(uint32_t x, uint32_t y) {
        if (const auto picked = Renderer::Get().GetActive()->Pick(x, y))
            PublishEvent(EntitySelectedEvent{ *picked });
    }

    Ref<EditorContext> m_Ctx;
    Gizmo              m_Gizmo;
    SceneIcons         m_Icons;
};
