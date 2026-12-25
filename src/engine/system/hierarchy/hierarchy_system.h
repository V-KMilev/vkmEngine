#pragma once

#include <vector>

#include "core/frame/hidden_set.h"
#include "core/system.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Works out the world matrix of every entity in a hierarchy (WorldTransform), and which entities are hidden (HiddenSet).
 *
 * docs/ecs/hierarchy.md, "When world poses are worked out", says how.
 */
class HierarchySystem : public System {
    public:
        HierarchySystem() = default;
        ~HierarchySystem() override = default;

        HierarchySystem(const HierarchySystem& other) = delete;
        HierarchySystem& operator=(const HierarchySystem& other) = delete;

        HierarchySystem(HierarchySystem && other) = delete;
        HierarchySystem& operator=(HierarchySystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        /**
         * @brief Work out the world matrix of every entity that has a Hierarchy.
         *
         * @param scene Its WorldTransform components are written.
         */
        void resolve(Scene& scene);

    private:
        std::vector<EntityId> m_level;   ///< A member so that it keeps its memory.
        std::vector<EntityId> m_next;    ///< The level below it.
        HiddenSet             m_hidden;  ///< Published as FrameContext::hidden.
};

} // namespace Vkm::Engine
