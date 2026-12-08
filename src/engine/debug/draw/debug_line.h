#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief How a debug drawing looks where the scene is in front of it.
 */
enum class DebugDepth : uint8_t {
    Ghosted,  ///< Faint and dotted where the scene hides it
    Hidden,   ///< Not drawn where the scene hides it
    OnTop,    ///< Drawn over everything

    Count  ///< Keep last.
};

/**
 * @brief One segment of a debug drawing.
 *
 * The layout is std430, as shaders/opengl/overlay/debug_draw reads it.
 */
struct alignas(16) DebugLine {
    glm::vec3 a{0.0f};
    float     width = 0.0f;  ///< In points
    glm::vec3 b{0.0f};       ///< Equal to `a` for a round dot
    uint32_t  color = 0;     ///< Display RGBA8, red in the low byte
    uint32_t  flags = 0;     ///< DebugDepth in bits 0-1
};
static_assert(sizeof(DebugLine) == 48, "DebugLine is shaders/opengl/overlay/debug_draw's record");

} // namespace Vkm::Engine
