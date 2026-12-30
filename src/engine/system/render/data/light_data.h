#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/light/light.h"

namespace Vkm::Engine {

/**
 * @brief One light affecting the frame, resolved to world space.
 */
struct LightData {
    LightType type = LightType::Directional;

    uint32_t  entitySlot = 0;                ///< The entity slot it was gathered from: a stable tie-break for shadow atlas slots, as list order moves when another light is destroyed.
    glm::vec3 color      = glm::vec3(0.0f);
    float     intensity  = 0.0f;
    float     wave       = 1.0f;             ///< The share of intensity it shines with this frame (flickerWave)
    glm::vec3 position   = glm::vec3(0.0f);
    glm::vec3 direction  = glm::vec3(0.0f);  ///< Travel direction; used by directional/spot

    float radius         = 0.0f;  ///< Attenuation radius (point/spot)
    float innerConeAngle = 0.0f;  ///< Spot: full-brightness cone (radians)
    float outerConeAngle = 0.0f;  ///< Spot: falloff edge (radians)

    LightShadows shadows        = LightShadows::None;  ///< Light::shadows. When Baked, fixed meshes take its shadow from their lightmap.
    float        shadowDistance = 0.0f;                ///< Directional only: world distance the cascades cover.
    int          shadowPriority = 0;                   ///< Light::shadowPriority.
    float        sourceRadius   = 0.0f;                ///< Light::sourceRadius; zero is a point.

    bool inCaptures = true;  ///< Light::inCaptures. False for a particle emitter's light (ParticleEmitter::lightIntensity), which is gone in a moment.

    float captureShare = 1.0f;  ///< The share of intensity that captures take: of a directional light, what the clouds let through on average (Clouds::sunlight()), in steps, as a capture shows no single cloud.
};

/**
 * @brief The lowest-slot directional light that casts shadows: the sun a shadow is drawn for.
 *
 * Not always the key light: a key light that casts none leaves the sun's shadow to the next.
 *
 * @param lights The frame's lights.
 * @return That light, or null when no directional light casts.
 */
inline const LightData* lowestSlotDirectionalCaster(const std::vector<LightData>& lights) {
    const LightData* sun = nullptr;
    for (const LightData& light : lights) {
        if (light.type != LightType::Directional || light.shadows == LightShadows::None) continue;
        if (!sun || light.entitySlot < sun->entitySlot) sun = &light;
    }
    return sun;
}

} // namespace Vkm::Engine
