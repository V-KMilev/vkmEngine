#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"
#include "ecs/component/render/camera.h"

namespace Vkm::Engine {

/**
 * @brief A view an authoring host renders the frame through instead of the scene's active camera.
 *
 * It is the scene camera `through` or, when that is empty, the free view the other fields describe, which the scene file does not store.
 */
struct HostView {
    EntityId  through{};                                     ///< A scene camera, active or not.
    Camera    camera;                                        ///< The free view's projection; `active` is not read.
    glm::vec3 position = glm::vec3(0.0f);                    ///< World space.
    glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);  ///< World space.
};

} // namespace Vkm::Engine
