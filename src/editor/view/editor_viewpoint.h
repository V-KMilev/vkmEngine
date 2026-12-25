#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief The place that the editor looks at a scene from.
 *
 * It is not an entity.
 *
 * The view does not roll, so the yaw and the pitch are its whole rotation.
 */
struct EditorViewpoint {
    static constexpr float FRAME_MARGIN    = 1.1f;                        ///< Frame stands this many times as far back as what it frames would just fit.
    static constexpr float FRAMED_NEAREST  = 1.0f - 1.0f / FRAME_MARGIN;  ///< What Frame framed is at least this many focus distances away, at any field of view,
    static constexpr float FRAMED_FARTHEST = 1.0f + 1.0f / FRAME_MARGIN;  ///< and at most this many.

    glm::vec3 position = glm::vec3(0.0f, 2.0f, 6.0f);
    float     yaw      = 0.0f;
    float     pitch    = 0.0f;
    float     focus    = glm::length(position);

    bool  orthographic = false;
    bool  untilTurned  = false;
    float orthoHeight  = 10.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::EditorViewpoint)
    VKM_F(position, "Where the view stands: by default back along +Z, facing the origin")
    VKM_F(yaw, "Its turn about world up, as Math::fromYawPitch takes it")
    VKM_F(pitch, "Its tilt above the horizon")
    VKM_F(focus, 0.001f, 1000000.0f, "How far ahead lies what it orbits, in world units")
    VKM_F(orthographic, "Parallel projection, zoomed by Ortho Height")
    VKM_F(untilTurned, "Orthographic only until the view is turned, as after a click on an end of the corner's axes")
    VKM_F(orthoHeight, 0.001f, 1000000.0f, "Half the view's height in world units")
VKM_REFLECT_END()
