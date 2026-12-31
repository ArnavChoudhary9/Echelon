#pragma once

/**
 * @file SceneIcons.hpp
 * @brief An icon over the viewport picture for every light and camera, and the shape of the
 *        selected one (GizmoShapes.hpp). Editor only, drawn with ImGui over the finished picture.
 */

#include "EditorContext.hpp"
#include "GizmoShapes.hpp"

#include "imgui.h"

class SceneIcons {
public:
    /** @brief Draw over the picture at @p pos; returns the entity whose icon is under the mouse, or null. */
    entt::entity Draw(const EditorContext& ctx, const ImVec2& pos, const ImVec2& size) {
        // The same times the handles show: not over a running game, nor without a view.
        if (!ctx.Gizmo.Icons || !ctx.ViewValid || (ctx.IsPlaying && !ctx.IsPaused) || !ctx.ActiveScene ||
            size.x <= 0.0f || size.y <= 0.0f)
            return entt::null;
        const auto registry = ctx.ActiveScene->GetEntityRegistry().lock();
        if (!registry) return entt::null;
        entt::registry& reg = *registry;

        const glm::mat4 viewProjection = ctx.Projection * ctx.View;
        const glm::vec2 origin(pos.x, pos.y), extent(size.x, size.y);
        // Paused, the view is the game's camera: nothing of its own is shown.
        const entt::entity eye = ctx.IsPaused ? PrimaryCamera(reg) : entt::entity(entt::null);

        m_Icons.clear();
        const auto add = [&](entt::entity e) {
            const glm::vec3 position(ComputeWorldTransform(reg, e)[3]);
            if (const auto at = ProjectPoint(viewProjection, position, origin, extent); e != eye && at)
                m_Icons.push_back({ e, *at, -(ctx.View * glm::vec4(position, 1.0f)).z });
        };
        for (const entt::entity e : reg.view<LightComponent, TransformComponent>()) add(e);
        for (const entt::entity e : reg.view<CameraComponent, TransformComponent>())
            if (!reg.all_of<LightComponent>(e)) add(e);   // one icon an entity
        SortIcons(m_Icons);

        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);

        const entt::entity selected = ctx.Selection;
        if (selected != eye && reg.valid(selected) && reg.all_of<TransformComponent>(selected))
            DrawShapes(ctx, reg, selected, viewProjection, origin, extent);

        const float icon = ImGui::GetFontSize() * 1.75f;
        for (const SceneIcon& entry : m_Icons) {
            const auto* light = reg.try_get<LightComponent>(entry.Entity);
            const auto& texture = ctx.ViewportIcons[light ? static_cast<size_t>(light->Type) : 3];
            if (!texture) continue;
            const ImVec2 min(entry.At.x - icon * 0.5f, entry.At.y - icon * 0.5f), max(min.x + icon, min.y + icon);
            draw->AddImage(static_cast<ImTextureID>(texture->GetGpuTexture()->GetNativeHandle()), min, max,
                           ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, light && !light->Enabled ? 90 : 255));
        }
        draw->PopClipRect();

        const ImVec2 mouse = ImGui::GetMousePos();
        return IconAt(m_Icons, { mouse.x, mouse.y }, icon);
    }

private:
    static void DrawShapes(const EditorContext& ctx, entt::registry& reg, entt::entity e,
                           const glm::mat4& viewProjection, const glm::vec2& pos, const glm::vec2& size) {
        const auto lines = [&](const Segments& segments, ImU32 color) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImU32 shadow = IM_COL32(0, 0, 0, (color >> IM_COL32_A_SHIFT) / 2);
            // A dark edge under all of them first, so they show on a bright picture too.
            for (const auto& [width, c] : { std::pair{ 3.5f, shadow }, std::pair{ 1.5f, color } })
                for (const auto& [a, b] : segments)
                    if (const auto s = ProjectSegment(viewProjection, a, b, pos, size))
                        draw->AddLine({ s->first.x, s->first.y }, { s->second.x, s->second.y }, c, width);
        };

        if (const auto* light = reg.try_get<LightComponent>(e)) {
            const LightPose pose = LightPoseOf(reg, e);
            Segments shape;
            if (light->Type == LightType::Point) {
                shape = PointShape(pose.Position, light->Range);
            } else if (light->Type == LightType::Spot) {
                shape = SpotShape(pose.Position, pose.Direction, light->Range, light->InnerAngle, light->OuterAngle);
            } else {   // the sun has no reach: the arrows keep one size on screen
                const float w = (viewProjection * glm::vec4(pose.Position, 1.0f)).w;
                const float perPixel = 2.0f * std::abs(w) / (std::abs(ctx.Projection[1][1]) * size.y);
                shape = SunShape(pose.Position, pose.Direction, perPixel * ImGui::GetFontSize() * 6.0f);
            }
            lines(shape, IM_COL32(255, 200, 60, light->Enabled ? 255 : 90));
        }
        if (reg.all_of<CameraComponent>(e))
            lines(CameraShape(PlacedCamera(reg, e, static_cast<uint32_t>(ctx.ViewportSize.x),
                                           static_cast<uint32_t>(ctx.ViewportSize.y))),
                  IM_COL32(230, 235, 245, 255));
    }

    std::vector<SceneIcon> m_Icons;
};
