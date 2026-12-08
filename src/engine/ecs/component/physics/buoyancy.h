#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Makes a dynamic Rigidbody float on the water it is in.
 *
 * The body counts as the box around its Collider.
 */
struct Buoyancy {
    float buoyancy = 2.2f;
    float drag     = 1.6f;
    float righting = 6.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Buoyancy)
    VKM_F(buoyancy, 0.0f, 20.0f, "Lift wholly under, in gravities: above 1 it floats")
    VKM_F(drag, 0.0f, 50.0f, "How fast its speed through the water decays, wholly under")
    VKM_F(righting, 0.0f, 100.0f, "How fast it turns to lie along the surface")
VKM_REFLECT_END()
