#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Makes the surface of an entity's Mesh water, which bodies float on.
 *
 * docs/water.md, "Limits", says what it cannot do.
 */
struct Water {
    static constexpr float MOST_WATERLINE = 10.0f;  ///< In meters. The renderer sizes its search for a shore by it.

    float waves     = 0.0f;
    float ripples   = 0.5f;
    float flow      = 0.0f;
    float depth     = 10.0f;
    float foam      = 0.0f;
    float waterline = 0.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Water)
    VKM_F(waves, 0.0f, 1.0f, "Share of the scene's waves moving it: 0 a pond, 1 the sea")
    VKM_F(ripples, 0.0f, 1.0f, "Share of the scene's ripples it shows: 1 open water")
    VKM_F(flow, -20.0f, 20.0f, "How fast it runs along the mesh's +U: a river's strip")
    VKM_F(depth, 0.0f, 1000.0f, "How far below its surface it reaches; 0 has no bottom")
    VKM_F(foam, 0.0f, 1.0f, "How readily its squeezed crests whiten: 0 never")
    VKM_F(waterline, 0.0f, Water::MOST_WATERLINE, "Foam where it meets what stands in it; 0 none")
VKM_REFLECT_END()
