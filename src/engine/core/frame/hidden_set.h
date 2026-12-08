#pragma once

#include <cstdint>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief The entities a frame keeps out of sight and hearing: each Hidden one and everything below it, and each subtree a host hides (HostChrome::hiddenInView).
 *
 * HierarchySystem fills it once a frame. A question asked before then walks up instead (isHidden of the scene).
 */
class HiddenSet {
    public:
        HiddenSet()  = default;
        ~HiddenSet() = default;

        HiddenSet(const HiddenSet& other) = default;
        HiddenSet& operator=(const HiddenSet& other) = default;

        HiddenSet(HiddenSet && other) = default;
        HiddenSet& operator=(HiddenSet && other) = default;

    public:
        /**
         * @brief Mark what @p scene hides this frame, and nothing else.
         *
         * @param scene The world, whose Hidden entities are marked with their subtrees.
         * @param eye   Roots the host hides as well, each with its subtree; a dead one is passed over.
         */
        void fill(const Scene& scene, const std::vector<EntityId>& eye);

        /// Whether @p id is hidden; an entity made since the fill is not.
        bool contains(EntityId id) const {
            return id && id.slot() < m_bySlot.size() && m_bySlot[id.slot()] == id;
        }

        /// Whether nothing is hidden.
        bool empty() const { return m_marked.empty(); }

    private:
        /// Mark @p root and everything below it; a subtree marked already is not walked again.
        void markSubtree(const Scene& scene, EntityId root);

    private:
        std::vector<EntityId> m_bySlot;  ///< The hidden entity at its slot; none at another.
        std::vector<uint32_t> m_marked;  ///< The slots set, which the next fill clears.
        std::vector<EntityId> m_walk;    ///< The subtree being walked.
};

/**
 * @brief Whether the frame hides @p id.
 *
 * @param hidden The frame's set (FrameContext::hidden); null hides nothing.
 * @param id     The entity asked about.
 * @return True when it, or an entity above it, is hidden.
 */
inline bool isHidden(const HiddenSet* hidden, EntityId id) { return hidden && hidden->contains(id); }

} // namespace Vkm::Engine
