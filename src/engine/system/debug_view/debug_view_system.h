#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "core/system.h"
#include "system/debug_view/mesh_edges.h"

namespace Vkm::Engine {

/**
 * @brief Draws shapes for the scene's components with DebugDraw, for each category that is shown.
 *
 * What the host has selected (DebugDraw::setFocus) is in the highlight color, and its shapes are drawn while their category is not shown too.
 */
class DebugViewSystem : public System {
    public:
        DebugViewSystem() = default;
        ~DebugViewSystem() override = default;

        DebugViewSystem(const DebugViewSystem& other) = delete;
        DebugViewSystem& operator=(const DebugViewSystem& other) = delete;

        DebugViewSystem(DebugViewSystem && other) = delete;
        DebugViewSystem& operator=(DebugViewSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        MeshEdges               m_edges;  ///< Of the mesh colliders.
        std::vector<glm::mat4>  m_bones;  ///< The world matrices of one rig's bones.
        std::vector<Math::AABB> m_boxes;  ///< Around each entity in the focus.
};

} // namespace Vkm::Engine
