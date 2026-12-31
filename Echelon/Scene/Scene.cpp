#include "Scene.hpp"
#include "ECS/Components.hpp"
#include "Scene/TransformUtils.hpp"
#include "Core/Log.hpp"

#include "glm/gtc/matrix_transform.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Echelon {

    namespace {
        // Everything but the ID and the name, which the new entity already has.
        void CopyComponents(const EntityRegistry& s, entt::entity e, EntityRegistry& d, entt::entity nh) {
            if (s.all_of<TransformComponent>(e))    d.get<TransformComponent>(nh)          = s.get<TransformComponent>(e);
            if (s.all_of<RelationshipComponent>(e)) d.get<RelationshipComponent>(nh)       = s.get<RelationshipComponent>(e);
            if (s.all_of<MeshComponent>(e))         d.emplace_or_replace<MeshComponent>(nh,     s.get<MeshComponent>(e));
            if (s.all_of<MaterialComponent>(e))     d.emplace_or_replace<MaterialComponent>(nh, s.get<MaterialComponent>(e));
            if (s.all_of<CameraComponent>(e))       d.emplace_or_replace<CameraComponent>(nh,   s.get<CameraComponent>(e));
            if (s.all_of<LightComponent>(e))        d.emplace_or_replace<LightComponent>(nh,    s.get<LightComponent>(e));
            if (s.all_of<ScriptComponent>(e))       d.emplace_or_replace<ScriptComponent>(nh,   s.get<ScriptComponent>(e));
        }
    }

    Scene::Scene(const std::string& name)
        : m_Name(name)
    {
        m_EntityRegistry = CreateRef<EntityRegistry>();
        m_SelfRef = Ref<Scene>(this, [](Scene*) {});
    }

    Scene::~Scene() = default;

    // ------------------------------------------------------------------
    // Entity management
    // ------------------------------------------------------------------
    Entity Scene::AddEntity(const std::string& name) {
        return AddEntityWithUUID(UUID(), name);
    }

    Entity Scene::AddEntityWithUUID(UUID uuid, const std::string& name) {
        entt::entity entityHandle = m_EntityRegistry->create();
        Entity entity(entityHandle, CreateWeakRef(m_SelfRef));

        entity.AddComponent<IDComponent>(uuid);
        entity.AddComponent<CreationOrderComponent>(m_NextOrder++);
        entity.AddComponent<TransformComponent>();
        entity.AddComponent<TagComponent>(name);
        entity.AddComponent<RelationshipComponent>();

        m_SceneGraph.MarkDirty();
        return entity;
    }

    // Both overloads route through DestroyEntity so the entity is unlinked from its
    // parent/child relationships — a bare registry->destroy() left dangling UUIDs in
    // the scene graph. Children are promoted to root (destroyChildren = false).
    void Scene::RemoveEntity(const std::string& name) {
        auto view = m_EntityRegistry->view<TagComponent>();
        for (auto&& [entity, tag] : view.each()) {
            if (tag.Tag == name) {
                DestroyEntity(Entity(entity, CreateWeakRef(m_SelfRef)), /*destroyChildren=*/false);
                return;
            }
        }
    }

    void Scene::RemoveEntity(Entity entity) {
        DestroyEntity(entity, /*destroyChildren=*/false);
    }

    void Scene::DestroyEntity(Entity entity, bool destroyChildren) {
        if (!entity)
            return;

        // An explicit stack, so a deep subtree can't overflow the call stack.
        std::vector<Entity> pending{ entity };
        while (!pending.empty()) {
            Entity current = pending.back();
            pending.pop_back();
            if (!m_EntityRegistry->valid(static_cast<entt::entity>(current)))
                continue;   // listed twice: already destroyed

            // Unlink from the parent's child list so no dangling UUID remains.
            DetachFromParent(current);

            // Snapshot children before mutating — destroying entities swap-and-pops the
            // component pools, which would invalidate the live Children reference.
            const std::vector<UUID> children = current.GetComponent<RelationshipComponent>().Children;
            m_EntityRegistry->destroy(static_cast<entt::entity>(current));

            for (const auto& childUUID : children) {
                Entity childEntity = FindEntityByUUID(childUUID);
                if (!childEntity)
                    continue;
                if (destroyChildren)
                    pending.push_back(childEntity);     // remove the whole subtree
                else
                    DetachFromParent(childEntity);      // promote surviving children to root
            }
        }
        m_SceneGraph.MarkDirty();
    }

    Ref<Scene> Scene::Copy(const Ref<Scene>& src) {
        if (!src) return nullptr;
        Ref<Scene> dst = CreateRef<Scene>(src->GetName());

        auto srcReg = src->GetEntityRegistry().lock();
        auto dstReg = dst->GetEntityRegistry().lock();
        if (!srcReg || !dstReg) return dst;
        auto& s = *srcReg;
        auto& d = *dstReg;

        std::vector<entt::entity> ents;
        { auto view = s.view<IDComponent>(); ents.assign(view.begin(), view.end()); }
        for (auto it = ents.rbegin(); it != ents.rend(); ++it) {
            const entt::entity e = *it;
            const UUID uuid = s.get<IDComponent>(e).ID;
            const std::string name = s.all_of<TagComponent>(e) ? s.get<TagComponent>(e).Tag
                                                               : std::string("Entity");
            Entity ne = dst->AddEntityWithUUID(uuid, name);
            const entt::entity nh = static_cast<entt::entity>(ne);

            CopyComponents(s, e, d, nh);
            d.get<CreationOrderComponent>(nh) = s.get<CreationOrderComponent>(e);
        }
        dst->m_NextOrder = src->m_NextOrder;
        dst->MarkSceneGraphDirty();
        return dst;
    }

    std::vector<Entity> Scene::GetSubtree(Entity root) {
        if (!root || !m_EntityRegistry->valid(static_cast<entt::entity>(root))) return {};
        std::vector<Entity> tree{ root };
        if (root.GetComponent<RelationshipComponent>().Children.empty()) return tree;

        std::unordered_map<UUID, entt::entity> ids;
        for (auto&& [entity, id] : m_EntityRegistry->view<IDComponent>().each())
            ids.emplace(id.ID, entity);
        std::unordered_set<entt::entity> seen{ static_cast<entt::entity>(root) };   // a file can hold a cycle
        for (size_t i = 0; i < tree.size(); ++i)
            for (const UUID& child : tree[i].GetComponent<RelationshipComponent>().Children) {
                const auto found = ids.find(child);
                if (found != ids.end() && seen.insert(found->second).second)
                    tree.emplace_back(found->second, CreateWeakRef(m_SelfRef));
            }
        return tree;
    }

    Entity Scene::Clone(Entity source) {
        const std::vector<Entity> copies = CloneSubtree(GetSubtree(source));
        return copies.empty() ? Entity() : copies.front();
    }

    std::vector<Entity> Scene::CloneSubtree(const std::vector<Entity>& subtree) {
        std::vector<Entity> sources = subtree;   // Entity's accessors are not const
        if (sources.empty()) return {};

        std::vector<Entity> copies;
        std::unordered_map<UUID, UUID> ids;               // original -> copy
        std::unordered_map<std::string, std::string> texts;
        for (Entity& original : sources) {
            Entity copy = AddEntity(original.GetComponent<TagComponent>().Tag);
            CopyComponents(*m_EntityRegistry, original, *m_EntityRegistry, copy);
            const UUID from = original.GetComponent<IDComponent>().ID, to = copy.GetComponent<IDComponent>().ID;
            ids.emplace(from, to);
            texts.emplace(from.ToString(), to.ToString());
            copies.push_back(copy);
        }

        for (Entity& copy : copies) {
            auto& links = copy.GetComponent<RelationshipComponent>();
            if (links.Parent)
                if (const auto found = ids.find(*links.Parent); found != ids.end()) links.Parent = found->second;
            std::vector<UUID> children;   // a child that does not exist is dropped
            for (const UUID& child : links.Children)
                if (const auto found = ids.find(child); found != ids.end()) children.push_back(found->second);
            links.Children = std::move(children);

            if (!copy.HasComponent<ScriptComponent>()) continue;
            for (ScriptSlot& slot : copy.GetComponent<ScriptComponent>().Scripts)
                for (ScriptField& field : slot.Fields)
                    if (field.Type == "Entity" || field.Type.empty())
                        if (const auto found = texts.find(field.Value); found != texts.end()) field.Value = found->second;
        }

        // The root still names the original's parent, which does not list it yet.
        auto& links = copies.front().GetComponent<RelationshipComponent>();
        if (links.Parent) {
            if (Entity parent = FindEntityByUUID(*links.Parent))
                parent.GetComponent<RelationshipComponent>().Children.push_back(copies.front().GetComponent<IDComponent>().ID);
            else
                links.Parent = std::nullopt;
        }
        m_SceneGraph.MarkDirty();
        return copies;
    }

    void Scene::Clear() {
        m_EntityRegistry->clear();
        m_SceneGraph.MarkDirty();
    }

    // ------------------------------------------------------------------
    // Hierarchy helpers
    // ------------------------------------------------------------------
    bool Scene::SetParent(Entity child, Entity parent) {
        if (!child || !parent)
            return false;

        // Reject cycles: parenting under self or one of the child's descendants would
        // corrupt the graph and hang any hierarchy traversal.
        if (IsAncestorOf(child, parent))
            return false;

        // Detach from any previous parent first so the child is never listed twice.
        DetachFromParent(child);

        auto childUUID  = child.GetComponent<IDComponent>().ID;
        auto parentUUID = parent.GetComponent<IDComponent>().ID;

        child.GetComponent<RelationshipComponent>().Parent = parentUUID;

        auto& parentRC = parent.GetComponent<RelationshipComponent>();
        if (std::find(parentRC.Children.begin(), parentRC.Children.end(), childUUID)
                == parentRC.Children.end()) {
            parentRC.Children.push_back(childUUID);
        }

        m_SceneGraph.MarkDirty();
        return true;
    }

    void Scene::ReparentKeepingWorldTransform(Entity child, Entity newParent) {
        if (!child)
            return;
        // Bail on cycles before touching the transform so we never leave the child in
        // a half-reparented state.
        if (newParent && IsAncestorOf(child, newParent))
            return;

        const glm::mat4 childWorld = GetWorldTransform(child);

        glm::mat4 newLocal;
        if (newParent) {
            const glm::mat4 parentWorld = GetWorldTransform(newParent);
            newLocal = glm::inverse(parentWorld) * childWorld;
        } else {
            newLocal = childWorld;   // detaching to root: local space == world space
        }

        if (!DecomposeToTransform(newLocal, child.GetComponent<TransformComponent>())) {
            ECHELON_LOG_WARN("[Scene] Can't reparent '{}': its transform can't be kept (is a scale zero?)",
                             child.GetComponent<TagComponent>().Tag);
            return;
        }

        if (newParent)
            SetParent(child, newParent);
        else
            DetachFromParent(child);
    }

    glm::mat4 Scene::GetWorldTransform(Entity entity) {
        if (!entity)
            return glm::mat4(1.0f);
        return ComputeWorldTransform(*m_EntityRegistry, static_cast<entt::entity>(entity));
    }

    bool Scene::GetWorldTRS(Entity entity, glm::vec3& position, glm::vec3& eulerDegrees, glm::vec3& scale) {
        if (!entity)
            return false;
        TransformComponent world;
        if (!DecomposeToTransform(GetWorldTransform(entity), world))
            return false;
        position     = world.Position;
        eulerDegrees = world.Rotation;
        scale        = world.Scale;
        return true;
    }

    bool Scene::IsAncestorOf(Entity ancestor, Entity node) {
        if (!ancestor || !node)
            return false;

        const UUID ancestorUUID = ancestor.GetComponent<IDComponent>().ID;
        Entity cur = node;
        int guard = 0;
        while (cur && guard++ < 4096) {
            if (cur.GetComponent<IDComponent>().ID == ancestorUUID)
                return true;
            auto& rc = cur.GetComponent<RelationshipComponent>();
            if (!rc.Parent.has_value())
                break;
            cur = FindEntityByUUID(*rc.Parent);
        }
        return false;
    }

    void Scene::DetachFromParent(Entity entity) {
        if (!entity)
            return;
        auto& rc = entity.GetComponent<RelationshipComponent>();
        if (!rc.Parent.has_value())
            return;

        // Remove from previous parent's children list
        auto parentEntity = FindEntityByUUID(*rc.Parent);
        if (parentEntity) {
            auto& parentRC = parentEntity.GetComponent<RelationshipComponent>();
            auto childUUID = entity.GetComponent<IDComponent>().ID;
            parentRC.Children.erase(
                std::remove(parentRC.Children.begin(), parentRC.Children.end(), childUUID),
                parentRC.Children.end()
            );
        }

        rc.Parent = std::nullopt;
        m_SceneGraph.MarkDirty();
    }

    // ------------------------------------------------------------------
    // Lookup
    // ------------------------------------------------------------------
    Entity Scene::FindEntityByUUID(UUID uuid) {
        auto view = m_EntityRegistry->view<IDComponent>();
        for (auto&& [entity, id] : view.each()) {
            if (id.ID == uuid) {
                return Entity(entity, CreateWeakRef(m_SelfRef));
            }
        }
        return Entity(); // Invalid
    }
}
