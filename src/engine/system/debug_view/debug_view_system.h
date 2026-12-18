#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "core/system.h"

namespace Vkm::Engine {

/**
 * @brief Draws shapes for the scene's components with DebugDraw, for each category that is shown. What the host has selected (DebugDraw::setFocus) is in the highlight color.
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
        std::vector<glm::mat4> m_bones;  ///< The world matrices of one rig's bones.
};

} // namespace Vkm::Engine
