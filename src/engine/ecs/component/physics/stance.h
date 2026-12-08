#pragma once

#include <cstdint>

#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/// How a character holds itself: the height of its CharacterController's capsule, and the speed clips its Animator moves by.
enum class Stance : uint8_t {
    Standing,
    Crouched,
    Prone,
    Count
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::Stance, "Standing", "Crouched", "Prone")
