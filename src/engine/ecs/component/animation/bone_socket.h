#pragma once

#include <string>

#include "base/reflect/reflect.h"
#include "ecs/component/scene/transform.h"

namespace Vkm::Engine {

/**
 * @brief Makes an entity follow one bone of a rig, such as a weapon in a hand.
 *
 * The entity must be a direct child of the one with the Animator.
 */
struct BoneSocket {
    std::string bone;
    Transform   offset;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::BoneSocket)
    VKM_F(bone, "The bone of the rig above that it follows, by name; none places nothing")
    VKM_F(offset, "Where it sits on that bone")
VKM_REFLECT_END()
