#include "SceneGraph.hpp"
#include "ECS/Components.hpp"
#include "entt/entt.hpp"

namespace Echelon {

    const std::vector<UUID> SceneGraph::s_EmptyChildren = {};

    // ------------------------------------------------------------------
    // Rebuild
    // ------------------------------------------------------------------
    void SceneGraph::Rebuild(EntityRegistry& registry) {
        m_Nodes.clear();
        m_RootEntities.clear();

        // 1. Build a node for every entity that has an IDComponent.
        auto idView = registry.view<IDComponent>();
        for (auto&& [entity, id] : idView.each()) {
            UUID uuid = id.ID;

            SceneGraphNode node;
            node.EntityUUID = uuid;

            // If it has a RelationshipComponent, populate parent/children.
            if (registry.any_of<RelationshipComponent>(entity)) {
                const auto& rc = registry.get<RelationshipComponent>(entity);
                node.ParentUUID    = rc.Parent;
                node.ChildrenUUIDs = rc.Children;
            }

            m_Nodes[uuid] = std::move(node);
        }

        // 2. Determine root entities (no parent or parent not found).
        for (const auto& [uuid, node] : m_Nodes) {
            if (!node.ParentUUID.has_value() || m_Nodes.find(*node.ParentUUID) == m_Nodes.end()) {
                m_RootEntities.push_back(uuid);
            }
        }

        m_IsDirty = false;
    }

    // ------------------------------------------------------------------
    // Lazy helpers
    // ------------------------------------------------------------------
    void SceneGraph::EnsureUpToDate(EntityRegistry& registry) {
        if (m_IsDirty) {
            Rebuild(registry);
        }
    }

    const std::vector<UUID>& SceneGraph::GetRoots(EntityRegistry& registry) {
        EnsureUpToDate(registry);
        return m_RootEntities;
    }

    const std::vector<UUID>& SceneGraph::GetChildren(UUID entityUUID, EntityRegistry& registry) {
        EnsureUpToDate(registry);
        auto it = m_Nodes.find(entityUUID);
        if (it != m_Nodes.end())
            return it->second.ChildrenUUIDs;
        return s_EmptyChildren;
    }

    std::optional<UUID> SceneGraph::GetParent(UUID entityUUID, EntityRegistry& registry) {
        EnsureUpToDate(registry);
        auto it = m_Nodes.find(entityUUID);
        if (it != m_Nodes.end())
            return it->second.ParentUUID;
        return std::nullopt;
    }

    // ------------------------------------------------------------------
    // DFS Traversal
    // ------------------------------------------------------------------
    void SceneGraph::TraverseDFS(EntityRegistry& registry,
                                  const std::function<void(UUID uuid, int depth)>& callback) {
        EnsureUpToDate(registry);
        // An explicit stack, so a deep hierarchy can't overflow the call stack.
        std::vector<std::pair<UUID, int>> pending;
        for (auto root = m_RootEntities.rbegin(); root != m_RootEntities.rend(); ++root)
            pending.emplace_back(*root, 0);

        while (!pending.empty()) {
            const auto [uuid, depth] = pending.back();
            pending.pop_back();
            callback(uuid, depth);

            auto it = m_Nodes.find(uuid);
            if (it == m_Nodes.end())
                continue;
            const auto& children = it->second.ChildrenUUIDs;
            for (auto child = children.rbegin(); child != children.rend(); ++child)   // reversed: the first is popped first
                pending.emplace_back(*child, depth + 1);
        }
    }
}
