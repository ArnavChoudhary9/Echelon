#pragma once

/**
 * @file GizmoShapes.hpp
 * @brief The light and camera icons and shapes without their drawing: where a light shines, what a
 *        camera sees, projection with near-plane clipping, the shapes as line segments, icon clicks.
 */

#include "GizmoLogic.hpp"
#include "Echelon/Renderer/Camera.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

using Segments = std::vector<std::pair<glm::vec3, glm::vec3>>;

struct LightPose {
    glm::vec3 Position, Direction;
};

/**
 * @brief Where a light is and shines, as BaseRenderer::UploadLights (and the Compute renderer) has it:
 *        rotation X and Y only, neither roll nor the light's own scale; the parent's rotation and scale.
 */
inline LightPose LightPoseOf(entt::registry& reg, entt::entity e) {
    const glm::vec3 euler = glm::radians(reg.get<Echelon::TransformComponent>(e).Rotation);
    glm::vec3 dir = glm::normalize(glm::vec3(-std::sin(euler.y) * std::cos(euler.x),
                                              std::sin(euler.x),
                                             -std::cos(euler.y) * std::cos(euler.x)));
    if (const entt::entity parent = ParentOf(reg, e); parent != entt::null) {
        const glm::vec3 turned = glm::mat3(Echelon::ComputeWorldTransform(reg, parent)) * dir;
        if (glm::dot(turned, turned) > 0.0f) dir = glm::normalize(turned);
    }
    return { glm::vec3(Echelon::ComputeWorldTransform(reg, e)[3]), dir };
}

/** @brief The camera as Play would look through it (GetPrimaryCameraView), at the viewport's size. */
inline Echelon::Camera PlacedCamera(entt::registry& reg, entt::entity e, uint32_t width, uint32_t height) {
    const auto& component = reg.get<Echelon::CameraComponent>(e);
    Echelon::TransformComponent world = reg.get<Echelon::TransformComponent>(e);
    Echelon::DecomposeToTransform(Echelon::ComputeWorldTransform(reg, e), world);   // left local if it can't
    Echelon::Camera camera = component.Cam;
    camera.SetPosition(world.Position);
    camera.SetRotation(world.Rotation);
    if (!component.FixedAspect && width > 0 && height > 0) camera.SetViewportSize(width, height);
    camera.Recalculate();
    return camera;
}

/** @brief An arc of @p radius around @p center, in the plane of the unit axes @p u and @p v. */
inline void AddArc(Segments& out, const glm::vec3& center, const glm::vec3& u, const glm::vec3& v,
                   float radius, float from = 0.0f, float to = 6.2831853f) {
    if (!std::isfinite(to - from)) return;   // a NaN angle from a scene file
    const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(to - from) / 6.2831853f * 48.0f)));
    const auto at = [&](int i) {
        const float a = from + (to - from) * static_cast<float>(i) / static_cast<float>(steps);
        return center + radius * (u * std::cos(a) + v * std::sin(a));
    };
    for (int i = 0; i < steps; ++i) out.push_back({ at(i), at(i + 1) });
}

/** @brief Two unit axes at right angles to the unit @p dir. */
inline std::pair<glm::vec3, glm::vec3> Across(const glm::vec3& dir) {
    const glm::vec3 up = std::abs(dir.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    const glm::vec3 u = glm::normalize(glm::cross(dir, up));
    return { u, glm::cross(dir, u) };
}

/** @brief Parallel rays of @p length from a small disc, with a head on the middle one. */
inline Segments SunShape(const glm::vec3& position, const glm::vec3& dir, float length) {
    Segments out;
    const auto [u, v] = Across(dir);
    const float r = length * 0.2f;
    AddArc(out, position, u, v, r);
    for (const glm::vec3& offset : { glm::vec3(0.0f), u * r, -u * r, v * r, -v * r })
        out.push_back({ position + offset, position + offset + dir * length });
    const glm::vec3 tip = position + dir * length, back = tip - dir * (length * 0.2f);
    for (const glm::vec3& side : { u, -u, v, -v }) out.push_back({ tip, back + side * (length * 0.08f) });
    return out;
}

/** @brief Three circles of the sphere the light reaches. */
inline Segments PointShape(const glm::vec3& position, float range) {
    Segments out;
    range = std::max(0.0f, range);   // below zero the light reaches nothing
    AddArc(out, position, { 1, 0, 0 }, { 0, 1, 0 }, range);
    AddArc(out, position, { 1, 0, 0 }, { 0, 0, 1 }, range);
    AddArc(out, position, { 0, 1, 0 }, { 0, 0, 1 }, range);
    return out;
}

/**
 * @brief The inner and outer cones, half-angles in degrees. The range is the distance from the light,
 *        so a cone's sides are that long; the outer one is closed by two arcs of the reach.
 */
inline Segments SpotShape(const glm::vec3& position, const glm::vec3& dir, float range,
                          float innerDegrees, float outerDegrees) {
    Segments out;
    const auto [u, v] = Across(dir);
    range = std::max(0.0f, range);
    // The shader only sees the cosine, so -30 and 390 light what 30 does.
    const auto half = [](float degrees) { return std::acos(std::cos(glm::radians(degrees))); };
    const float outer = half(outerDegrees);
    // An inner angle above the outer one gives a hard edge at the outer one.
    const float inner = std::min(half(innerDegrees), outer);
    for (const float angle : { outer, inner }) {
        const glm::vec3 center = position + dir * (range * std::cos(angle));
        const float radius = range * std::sin(angle);
        AddArc(out, center, u, v, radius);
        for (const glm::vec3& side : { u, -u, v, -v }) out.push_back({ position, center + side * radius });
    }
    AddArc(out, position, dir, u, range, -outer, outer);
    AddArc(out, position, dir, v, range, -outer, outer);
    return out;
}

/**
 * @brief The edges of what @p camera sees, near to far; a perspective one that reaches past
 *        @p guide units also gets the frame at that distance, as the far one is usually out of sight.
 */
inline Segments CameraShape(const Echelon::Camera& camera, float guide = 5.0f) {
    const glm::mat4 toWorld = glm::inverse(camera.GetViewProjection());
    std::array<glm::vec3, 8> corner;   // near 0..3, far 4..7, going round
    for (int i = 0; i < 8; ++i) {
        const int j = i % 4;
        const glm::vec4 p = toWorld * glm::vec4(j == 1 || j == 2 ? 1.0f : -1.0f, j >= 2 ? 1.0f : -1.0f,
                                                i < 4 ? -1.0f : 1.0f, 1.0f);
        corner[i] = glm::vec3(p) / p.w;
    }
    Segments out;
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        out.push_back({ corner[i], corner[next] });
        out.push_back({ corner[4 + i], corner[4 + next] });
        out.push_back({ corner[i], corner[4 + i] });
    }
    const float nearClip = camera.GetNearClip(), farClip = camera.GetFarClip();
    if (camera.GetProjectionType() == Echelon::ProjectionType::Perspective && guide > nearClip && guide < farClip) {
        const float t = (guide - nearClip) / (farClip - nearClip);
        for (int i = 0; i < 4; ++i)
            out.push_back({ glm::mix(corner[i], corner[4 + i], t),
                            glm::mix(corner[(i + 1) % 4], corner[4 + (i + 1) % 4], t) });
    }
    return out;
}

/** @brief Clip space to the picture's pixels (@p pos its top-left corner). */
inline glm::vec2 ToScreen(const glm::vec4& clip, const glm::vec2& pos, const glm::vec2& size) {
    return { pos.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, pos.y + (0.5f - clip.y / clip.w * 0.5f) * size.y };
}

/** @brief The point on the picture, or nothing when it is behind the near plane. */
inline std::optional<glm::vec2> ProjectPoint(const glm::mat4& viewProjection, const glm::vec3& point,
                                             const glm::vec2& pos, const glm::vec2& size) {
    const glm::vec4 clip = viewProjection * glm::vec4(point, 1.0f);
    if (!(clip.z + clip.w > 0.0f) || !(clip.w > 0.0f)) return std::nullopt;
    return ToScreen(clip, pos, size);
}

/** @brief The part of the segment in front of the near plane, on the picture. */
inline std::optional<std::pair<glm::vec2, glm::vec2>> ProjectSegment(const glm::mat4& viewProjection,
        const glm::vec3& a, const glm::vec3& b, const glm::vec2& pos, const glm::vec2& size) {
    glm::vec4 p = viewProjection * glm::vec4(a, 1.0f), q = viewProjection * glm::vec4(b, 1.0f);
    const float dp = p.z + p.w, dq = q.z + q.w;   // distance to the near plane, in clip space
    if (!(dp > 0.0f) && !(dq > 0.0f)) return std::nullopt;
    if (!(dp > 0.0f)) p = glm::mix(p, q, dp / (dp - dq));
    if (!(dq > 0.0f)) q = glm::mix(q, p, dq / (dq - dp));
    if (!(p.w > 0.0f) || !(q.w > 0.0f)) return std::nullopt;
    return std::make_pair(ToScreen(p, pos, size), ToScreen(q, pos, size));
}

struct SceneIcon {
    entt::entity Entity{ entt::null };
    glm::vec2    At{ 0.0f };       // the middle, on the picture
    float        Depth = 0.0f;     // in front of the camera
};

/** @brief Farthest first: the order to draw them in. */
inline void SortIcons(std::vector<SceneIcon>& icons) {
    std::stable_sort(icons.begin(), icons.end(), [](const SceneIcon& a, const SceneIcon& b) { return a.Depth > b.Depth; });
}

/** @brief The topmost of the sorted icons under @p mouse, so the one nearest the camera; or null. */
inline entt::entity IconAt(const std::vector<SceneIcon>& icons, const glm::vec2& mouse, float size) {
    for (auto it = icons.rbegin(); it != icons.rend(); ++it)
        if (std::abs(mouse.x - it->At.x) <= size * 0.5f && std::abs(mouse.y - it->At.y) <= size * 0.5f)
            return it->Entity;
    return entt::null;
}
