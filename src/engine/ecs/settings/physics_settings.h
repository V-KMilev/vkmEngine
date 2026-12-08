#pragma once

#include <glm/glm.hpp>

#include "vkm_physics/stepper.h"

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief The settings of the physics world, read in each fixed step.
 */
struct PhysicsSettings {
    static constexpr int MAX_SUB_STEPS = 4 * Physics::MIN_SUB_STEPS;  ///< vkmPhysics has no limit of its own, and a file that asks for a billion would hang the tick.

    glm::vec3 gravity  = {0.0f, -9.81f, 0.0f};
    int       subSteps = Physics::MIN_SUB_STEPS;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::PhysicsSettings)
    VKM_F(gravity, -Vkm::Physics::MAX_ACCELERATION, Vkm::Physics::MAX_ACCELERATION, "The world's gravity: past vkmPhysics' MAX_ACCELERATION at a body's gravityScale, the body is left out")
    VKM_F(subSteps, Vkm::Physics::MIN_SUB_STEPS, PhysicsSettings::MAX_SUB_STEPS, "The solve's sub-steps in each step of the physics, by default vkmPhysics' fewest, the cheapest it holds: more holds heavier loads, at more cost. A tick is one step, or several below 60 ticks a second")
VKM_REFLECT_END()
