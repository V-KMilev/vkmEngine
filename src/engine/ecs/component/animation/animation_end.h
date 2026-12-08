#pragma once

#include <cstdint>

namespace Vkm::Engine {

/// What a clip started by Animator::crossFadeTo() does at its end.
enum class AnimationEnd : uint8_t {
    Loop,
    Hold   ///< It stops on its last pose.
};

} // namespace Vkm::Engine
