#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Keeps an entity and everything below it off the network, so that each end runs its own copy.
 *
 * It is for what every end can work out for itself, such as scenery that moves by the clock. What a behavior creates only on its own machine has it too (BehaviorBase::spawn).
 */
struct NetLocal {};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::NetLocal)
VKM_REFLECT_END()
