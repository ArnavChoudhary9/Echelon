#pragma once

/**
 * @file GizmoLogic.hpp
 * @brief The viewport handles without their drawing: what a drag writes back, when an entity
 *        gets handles, and the remembered settings.
 */

#include "Echelon/Core/FileUtils.hpp"
#include "Echelon/Core/Log.hpp"
#include "Echelon/ECS/Components.hpp"
#include "Echelon/Scene/TransformUtils.hpp"

#include <yaml-cpp/yaml.h>

#include <cmath>
#include <string>

enum class GizmoMode { Move, Rotate, Scale };

struct GizmoSettings {
    GizmoMode Mode       = GizmoMode::Move;
    bool      Local      = false;   // axes; scale is always local
    bool      Snap       = false;   // without holding Ctrl
    bool      Icons      = true;    // light and camera icons and shapes
    float     MoveStep   = 0.5f;    // units
    float     RotateStep = 15.0f;   // degrees
    float     ScaleStep  = 0.1f;    // of the size at the start of the drag

    /** @brief Keeps the defaults for whatever the file lacks or has wrong. */
    void Load(const Echelon::fs::path& file) {
        std::error_code ec;
        if (file.empty() || !Echelon::fs::exists(file, ec)) return;
        try {
            const YAML::Node node = YAML::LoadFile(file.string());
            Local = node["Local"].as<bool>(Local);
            Snap  = node["Snap"].as<bool>(Snap);
            Icons = node["Icons"].as<bool>(Icons);
            const auto step = [&node](const char* key, float& value) {
                const float read = node[key].as<float>(value);
                if (std::isfinite(read) && read > 0.0f) value = read;
            };
            step("MoveStep", MoveStep);
            step("RotateStep", RotateStep);
            step("ScaleStep", ScaleStep);
        } catch (const std::exception& e) {
            ECHELON_LOG_WARN("[Editor] Can't read '{}': {}", file.string(), e.what());
        }
    }

    void Save(const Echelon::fs::path& file) const {
        if (file.empty()) return;
        YAML::Emitter out;
        out << YAML::BeginMap
            << YAML::Key << "Local" << YAML::Value << Local
            << YAML::Key << "Snap" << YAML::Value << Snap
            << YAML::Key << "Icons" << YAML::Value << Icons
            << YAML::Key << "MoveStep" << YAML::Value << MoveStep
            << YAML::Key << "RotateStep" << YAML::Value << RotateStep
            << YAML::Key << "ScaleStep" << YAML::Value << ScaleStep
            << YAML::EndMap;
        if (!Echelon::WriteFileAtomic(file, std::string(out.c_str()) + "\n"))
            ECHELON_LOG_WARN("[Editor] The handle settings will not be remembered: couldn't write {}", file.string());
    }
};

/** @brief The same rotation (degrees, Z*Y*X as TransformComponent) in the numbers nearest @p last. */
inline glm::vec3 EulerNear(const glm::mat3& m, const glm::vec3& last) {
    const float cosY = std::hypot(m[0][0], m[0][1]);
    glm::vec3 e;
    e.y = glm::degrees(std::atan2(-m[0][2], cosY));
    if (cosY > 1e-4f) {
        e.x = glm::degrees(std::atan2(m[1][2], m[2][2]));
        e.z = glm::degrees(std::atan2(m[0][1], m[0][0]));
    } else {   // looking straight up or down: only x and z together are fixed, so z stays
        const float side = m[0][2] < 0.0f ? 1.0f : -1.0f;
        e.z = last.z;
        e.x = glm::degrees(std::atan2(side * m[1][0], m[1][1])) + side * last.z;
    }
    const auto unwrap = [&last](glm::vec3 v) {
        for (int i = 0; i < 3; ++i) v[i] -= 360.0f * std::round((v[i] - last[i]) / 360.0f);
        return v;
    };
    const glm::vec3 a = unwrap(e), b = unwrap({ e.x + 180.0f, 180.0f - e.y, e.z + 180.0f });
    return glm::dot(a - last, a - last) <= glm::dot(b - last, b - last) ? a : b;
}

/** @brief False where a drag cannot be written back: a parent or an entity with a zero scale. */
inline bool CanHaveHandles(const glm::mat4& parentWorld, const Echelon::TransformComponent& tc) {
    for (int i = 0; i < 3; ++i)
        if (std::abs(tc.Scale[i]) < 1e-6f) return false;
    // Relative to the parent's size: two small scales in a row are not a zero one.
    const glm::mat3 p(parentWorld);
    return std::abs(glm::determinant(p)) > 1e-6f * glm::length(p[0]) * glm::length(p[1]) * glm::length(p[2]);
}

/**
 * @brief Write the dragged world matrix into the local transform, only the part being edited.
 * @p start and @p startWorld are from the beginning of the drag.
 */
inline void ApplyHandle(GizmoMode mode, const glm::mat4& parentWorld, const glm::mat4& world,
                        const Echelon::TransformComponent& start, const glm::mat4& startWorld,
                        Echelon::TransformComponent& tc) {
    if (mode == GizmoMode::Move) {
        tc.Position = glm::vec3(glm::inverse(parentWorld) * world[3]);
    } else if (mode == GizmoMode::Scale) {   // handles only give factors above 0, so signs stay
        for (int i = 0; i < 3; ++i)
            tc.Scale[i] = start.Scale[i] * glm::length(glm::vec3(world[i])) / glm::length(glm::vec3(startWorld[i]));
    } else {
        glm::mat3 r = glm::mat3(glm::inverse(parentWorld) * world);
        // Dividing by the signed scale keeps a mirrored entity mirrored. A parent with uneven scale
        // leaves shear, which a transform cannot hold: squared up here.
        r[0] = glm::normalize(r[0] / start.Scale.x);
        r[1] /= start.Scale.y;
        r[1] = glm::normalize(r[1] - r[0] * glm::dot(r[0], r[1]));
        r[2] = glm::cross(r[0], r[1]);
        tc.Rotation = EulerNear(r, tc.Rotation);
    }
}

/**
 * @brief The view and projection to give ImGuizmo for the handles at @p at; x, y and w on screen
 *        stay as they are. A perspective pair is left alone.
 *
 * ImGuizmo starts its mouse ray at clip depth 0, the middle of an orthographic range, and a move drag
 * mirrors whatever is in front of that start. So depth is replaced: the ray starts at the eye, and the
 * eye is moved along its own axis until the entity is far in front of it.
 *
 * It also reads which way the camera looks from the w row, which is zero here, and draws the far half
 * of each rotation ring: a vanishing term gives it the sign and leaves w at 1.
 */
inline void HandleCamera(glm::mat4& view, glm::mat4& projection, const glm::vec3& at) {
    if (projection[3][3] != 1.0f) return;
    const float distance = 200.0f / std::abs(projection[1][1]);   // 100 view heights
    view[3][2] -= distance + (view * glm::vec4(at, 1.0f)).z;
    projection[2][2] = -0.5f / distance;                          // clip depth 0 to 1: eye to twice that
    projection[3][2] = 0.0f;
    projection[2][3] = -1e-30f;
}

/**
 * @brief The axes of @p world (or the world's, unless @p local) that point so nearly into the screen
 *        that ImGuizmo does not draw them. It still lets them be grabbed, so they are masked.
 */
inline glm::bvec3 AxesIntoScreen(const glm::mat4& view, const glm::mat4& projection, const glm::mat4& world, bool local) {
    const glm::vec3 sight = projection[3][3] == 1.0f ? glm::vec3(0.0f, 0.0f, -1.0f)
                                                     : glm::normalize(glm::vec3(view * world[3]));
    glm::bvec3 into;
    for (int i = 0; i < 3; ++i) {
        const glm::vec3 axis = local ? glm::vec3(world[i]) : glm::vec3(glm::mat3(1.0f)[i]);
        const float along = glm::dot(glm::normalize(glm::mat3(view) * axis), sight);
        into[i] = 1.0f - along * along < 0.04f;   // under 0.2 of its length shows, ImGuizmo's limit
    }
    return into;
}

/** @brief The camera Play looks through: the first Primary one, as GetPrimaryCameraView takes it. */
inline entt::entity PrimaryCamera(entt::registry& reg) {
    for (auto&& [entity, camera, tc] : reg.view<Echelon::CameraComponent, Echelon::TransformComponent>().each())
        if (camera.Primary) return entity;
    return entt::null;
}

inline entt::entity ParentOf(entt::registry& reg, entt::entity e) {
    const auto* rel = reg.try_get<Echelon::RelationshipComponent>(e);
    return rel && rel->Parent ? Echelon::Detail::FindEntityByUUID(reg, *rel->Parent) : entt::entity(entt::null);
}

/** @brief True if moving @p entity moves @p camera: it is the camera or one of its parents. */
inline bool Carries(entt::registry& reg, entt::entity entity, entt::entity camera) {
    for (int depth = 0; reg.valid(camera) && depth < 4096; ++depth, camera = ParentOf(reg, camera))
        if (camera == entity) return true;
    return false;
}
