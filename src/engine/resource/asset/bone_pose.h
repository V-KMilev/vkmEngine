#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Vkm::Engine {

/**
 * @brief A bone's position, rotation and scale relative to its parent (Transform::fromPose).
 *
 * A cooked rig holds these bytes as they are, so a change of the layout needs a new COOKER_VERSION.
 */
struct BonePose {
    glm::vec3 position = {0.0f, 0.0f, 0.0f};
    glm::quat rotation = {1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale    = {1.0f, 1.0f, 1.0f};
};

} // namespace Vkm::Engine
