#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

namespace HierarchyOperations {

void setParent(Scene& scene, EntityId child, EntityId parent, EntityId before);
void removeFromParent(Scene& scene, EntityId entity);

} // namespace HierarchyOperations

/**
 * @brief The place of an entity in the hierarchy.
 *
 * Only HierarchyOperations::setParent and removeFromParent write the links.
 */
class Hierarchy {
    public:
        Hierarchy()  = default;
        ~Hierarchy() = default;

        Hierarchy(const Hierarchy& other) = default;
        Hierarchy& operator=(const Hierarchy& other) = default;

        Hierarchy(Hierarchy && other) = default;
        Hierarchy& operator=(Hierarchy && other) = default;

    public:
        /// Null when there is none.
        EntityId parent() const { return m_parent; }

        /// Null when there is none.
        EntityId firstChild() const { return m_firstChild; }

        /// The next child of the same parent, or null for the last one.
        EntityId nextSibling() const { return m_nextSibling; }

    private:
        friend void HierarchyOperations::setParent(Scene&, EntityId, EntityId, EntityId);
        friend void HierarchyOperations::removeFromParent(Scene&, EntityId);

    private:
        EntityId m_parent{};
        EntityId m_firstChild{};
        EntityId m_lastChild{};    ///< Null when there are no children.
        EntityId m_nextSibling{};
        EntityId m_prevSibling{};  ///< Null for the first child.
};

} // namespace Vkm::Engine
