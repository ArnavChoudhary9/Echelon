#include "SceneSerializer.hpp"
#include "Scene.hpp"
#include "ECS/Components.hpp"
#include "Core/FileUtils.hpp"
#include "Core/Log.hpp"
#include "Core/Version.hpp"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Echelon {

    namespace {
        // Traversals elsewhere recurse once per level (RenderGraph, Hierarchy panel), so cap the depth.
        constexpr int kMaxHierarchyDepth = 1024;

        /**
         * @brief Make the parent/child links of freshly loaded entities consistent.
         *
         * Parent is authoritative (world transforms use it); Children only gives the order.
         * @param entities Every loaded entity, in file order.
         */
        void RepairHierarchy(EntityRegistry& registry, const std::vector<entt::entity>& entities) {
            std::unordered_map<UUID, entt::entity> byId;
            for (auto e : entities)
                byId[registry.get<IDComponent>(e).ID] = e;

            auto parentOf = [&](entt::entity e) -> std::optional<UUID>& {
                return registry.get<RelationshipComponent>(e).Parent;
            };

            // 1. Cut parents that are unknown, close a loop or are nested too deep.
            size_t cut = 0;
            std::unordered_map<entt::entity, int> depths;   // 0 = on the path being walked
            std::vector<entt::entity> path;
            for (auto e : entities) {
                path.clear();
                for (auto current = e; depths.try_emplace(current, 0).second;) {
                    path.push_back(current);
                    auto& parent = parentOf(current);
                    if (!parent)
                        break;
                    auto it = byId.find(*parent);
                    auto seen = it != byId.end() ? depths.find(it->second) : depths.end();
                    if (it == byId.end() || (seen != depths.end() && seen->second == 0)) {
                        parent.reset();
                        ++cut;
                        break;
                    }
                    current = it->second;
                }
                for (auto node = path.rbegin(); node != path.rend(); ++node) {
                    auto& parent = parentOf(*node);
                    int depth = parent ? depths[byId[*parent]] + 1 : 1;
                    if (depth > kMaxHierarchyDepth) {
                        parent.reset();
                        ++cut;
                        depth = 1;
                    }
                    depths[*node] = depth;
                }
            }
            if (cut > 0)
                ECHELON_LOG_WARN("[SceneSerializer] {} invalid parent link(s) (unknown, looping or too deep); "
                                 "those entities are now at the root", cut);

            // 2. Rebuild Children from Parent: listed children first, in their order.
            std::unordered_set<entt::entity> placed;
            for (auto e : entities) {
                const UUID id = registry.get<IDComponent>(e).ID;
                auto& children = registry.get<RelationshipComponent>(e).Children;
                std::erase_if(children, [&](const UUID& child) {
                    auto it = byId.find(child);
                    return it == byId.end() || parentOf(it->second) != id || !placed.insert(it->second).second;
                });
            }
            for (auto e : entities)
                if (const auto& parent = parentOf(e); parent && !placed.contains(e))
                    registry.get<RelationshipComponent>(byId[*parent]).Children.push_back(registry.get<IDComponent>(e).ID);
        }
    }

    SceneSerializer::SceneSerializer(const Ref<Scene>& scene)
        : m_Scene(scene) {}

    // ------------------------------------------------------------------
    // Serialize
    // ------------------------------------------------------------------
    void SceneSerializer::SerializeEntity(Entity entity, YAML::Emitter& out) const {
        out << YAML::BeginMap; // Entity

        // IDComponent (required)
        if (entity.HasComponent<IDComponent>()) {
            entity.GetComponent<IDComponent>().Serialize(out);
        }

        // TagComponent
        if (entity.HasComponent<TagComponent>()) {
            entity.GetComponent<TagComponent>().Serialize(out);
        }

        // TransformComponent
        if (entity.HasComponent<TransformComponent>()) {
            entity.GetComponent<TransformComponent>().Serialize(out);
        }

        // RelationshipComponent
        if (entity.HasComponent<RelationshipComponent>()) {
            entity.GetComponent<RelationshipComponent>().Serialize(out);
        }

        // MeshComponent
        if (entity.HasComponent<MeshComponent>()) {
            entity.GetComponent<MeshComponent>().Serialize(out);
        }

        // CameraComponent
        if (entity.HasComponent<CameraComponent>()) {
            entity.GetComponent<CameraComponent>().Serialize(out);
        }

        // MaterialComponent
        if (entity.HasComponent<MaterialComponent>()) {
            entity.GetComponent<MaterialComponent>().Serialize(out);
        }

        // LightComponent
        if (entity.HasComponent<LightComponent>()) {
            entity.GetComponent<LightComponent>().Serialize(out);
        }

        // ScriptComponent (an empty one is not worth a newer file version)
        if (entity.HasComponent<ScriptComponent>() && !entity.GetComponent<ScriptComponent>().Scripts.empty()) {
            entity.GetComponent<ScriptComponent>().Serialize(out);
        }

        out << YAML::EndMap; // Entity
    }

    bool SceneSerializer::Serialize(const fs::path& filepath) const {
        auto registry = m_Scene->GetEntityRegistry().lock();
        bool scripted = false;
        if (registry)
            for (auto&& [entity, component] : registry->view<ScriptComponent>().each())
                scripted |= !component.Scripts.empty();

        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Version"  << YAML::Value << (scripted ? kSceneFileVersion : kFileVersion);
        out << YAML::Key << "Scene"    << YAML::Value << m_Scene->GetName();
        out << YAML::Key << "Entities" << YAML::Value << YAML::BeginSeq;

        if (registry) {
            // Oldest first, so loading restores the order. EnTT's own changes when an entity is destroyed.
            std::vector<std::pair<uint64_t, entt::entity>> ordered;
            for (auto&& [handle, order] : registry->view<CreationOrderComponent>().each())
                ordered.emplace_back(order.Index, handle);
            std::sort(ordered.begin(), ordered.end());
            for (const auto& [order, handle] : ordered) {
                Entity entity(handle, m_Scene);
                if (!entity)
                    continue;
                SerializeEntity(entity, out);
            }
        }

        out << YAML::EndSeq;
        out << YAML::EndMap;

        if (!BackupIfNewer(filepath, kSceneFileVersion) || !WriteFileAtomic(filepath, out.c_str())) {
            ECHELON_LOG_ERROR("[SceneSerializer] Could not write to {}", filepath.string());
            return false;
        }

        return true;
    }

    // ------------------------------------------------------------------
    // Deserialize
    // ------------------------------------------------------------------
    bool SceneSerializer::Deserialize(const fs::path& filepath) {
        if (!fs::exists(filepath)) {
            ECHELON_LOG_ERROR("[SceneSerializer] File not found: {}", filepath.string());
            return false;
        }

        YAML::Node data;
        try {
            data = YAML::LoadFile(filepath.string());
        }
        catch (const YAML::Exception& e) {
            ECHELON_LOG_ERROR("[SceneSerializer] YAML error: {}", e.what());
            return false;
        }
        WarnIfNewer(data, filepath, kSceneFileVersion);

        // An empty or cut-off file must not pass for an empty scene (Serialize writes `Entities: []`).
        if (!data.IsMap() || !data["Scene"] || (data["Entities"] && !data["Entities"].IsSequence())) {
            ECHELON_LOG_ERROR("[SceneSerializer] Not a valid scene file: {}", filepath.string());
            return false;
        }

        m_Scene->SetName(data["Scene"].as<std::string>("Untitled Scene"));
        m_Scene->Clear();

        auto entities = data["Entities"];
        if (!entities)
            return true; // Valid but empty scene

        std::unordered_set<UUID>  usedIds;
        std::vector<entt::entity> loaded;

        // Component Deserialize() helpers call node.as<T>(), which throws
        // YAML::TypedBadConversion on malformed / hand-edited data. Catch it so a
        // corrupt file can't leave the scene half-populated or crash the caller.
        try {
            for (const auto& entityNode : entities) {
                // Recover UUID
                UUID entityUUID;
                if (entityNode["IDComponent"])
                    entityUUID = entityNode["IDComponent"]["ID"].as<UUID>(UUID::Null());

                // Recover tag / name
                std::string name = "Entity";
                if (entityNode["TagComponent"])
                    name = entityNode["TagComponent"]["Tag"].as<std::string>("Entity");

                // Lookups are by ID, so a shared one would make edits hit the wrong entity.
                if (entityUUID.IsNull() || !usedIds.insert(entityUUID).second) {
                    ECHELON_LOG_WARN("[SceneSerializer] Entity '{}' has a duplicate or invalid ID; giving it a new one", name);
                    entityUUID = UUID();
                    usedIds.insert(entityUUID);
                }

                // Create entity with specific UUID
                Entity entity = m_Scene->AddEntityWithUUID(entityUUID, name);
                loaded.push_back(entity);

                // TransformComponent
                if (entityNode["TransformComponent"]) {
                    auto& tc = entity.GetComponent<TransformComponent>();
                    auto deserialized = TransformComponent::Deserialize(entityNode["TransformComponent"]);
                    tc.Position = deserialized.Position;
                    tc.Rotation = deserialized.Rotation;
                    tc.Scale    = deserialized.Scale;
                }

                // RelationshipComponent
                if (entityNode["RelationshipComponent"]) {
                    auto rc = RelationshipComponent::Deserialize(entityNode["RelationshipComponent"]);
                    if (entity.HasComponent<RelationshipComponent>()) {
                        entity.GetComponent<RelationshipComponent>() = rc;
                    } else {
                        entity.AddComponent<RelationshipComponent>(rc.Parent);
                        entity.GetComponent<RelationshipComponent>().Children = rc.Children;
                    }
                }

                // MeshComponent (reconstructs metadata only — GPU buffers
                // must be re-created by the application / renderer)
                if (entityNode["MeshComponent"]) {
                    auto mc = MeshComponent::Deserialize(entityNode["MeshComponent"]);
                    entity.AddComponent<MeshComponent>(mc);
                }

                // CameraComponent
                if (entityNode["CameraComponent"]) {
                    auto cc = CameraComponent::Deserialize(entityNode["CameraComponent"]);
                    entity.AddComponent<CameraComponent>(cc);
                }

                // MaterialComponent (pipeline ref is transient — reassigned by renderer)
                if (entityNode["MaterialComponent"]) {
                    auto mc = MaterialComponent::Deserialize(entityNode["MaterialComponent"]);
                    entity.AddComponent<MaterialComponent>(mc);
                }

                // LightComponent
                if (entityNode["LightComponent"]) {
                    auto lc = LightComponent::Deserialize(entityNode["LightComponent"]);
                    entity.AddComponent<LightComponent>(lc);
                }

                if (entityNode["ScriptComponent"])
                    entity.AddComponent<ScriptComponent>(ScriptComponent::Deserialize(entityNode["ScriptComponent"]));
            }
        }
        catch (const YAML::Exception& e) {
            ECHELON_LOG_ERROR("[SceneSerializer] Malformed entity in '{}': {}", filepath.string(), e.what());
            m_Scene->Clear();
            return false;
        }

        RepairHierarchy(*m_Scene->GetEntityRegistry().lock(), loaded);

        // Rebuild the scene graph after loading
        m_Scene->MarkSceneGraphDirty();

        return true;
    }
}
