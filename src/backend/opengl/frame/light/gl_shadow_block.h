#pragma once

#include <glm/glm.hpp>

#include "ecs/component/light/light.h"
#include "storage/light/gl_shadow_atlas.h"

namespace Vkm::Engine {

inline constexpr float MAX_RECEIVER_SLOPE = 6.0f;  ///< The steepest receiver an orthographic tile's filter follows, as a tangent; steeper is the light's grazing edge.

/**
 * @brief One 2D shadow map (std140) - a sun layer, a movers' tile, a spot map or the viewmodel's tile.
 *
 *   lightVP : world -> light clip space
 *   atlas   : xy = tile UV offset, zw = tile UV scale (sample = offset + uv*scale)
 *   params  : x = Light::SHADOW_BIAS, in texels at the receiver (biasSlide in
 *             shaders/opengl/include/shadows.glsl), y = world size of a shadow texel
 *             (a spot's at its range), z = far plane (the world depth an ortho tile's 0..1 spans;
 *             a spot's range), w = 1 for the filter over one compare (a movers' or the
 *             viewmodel's tile of a light with a size, under soft shadows); 0 otherwise
 *   shape   : x = normal-offset bias in this tile's texels (Light::SHADOW_NORMAL_BIAS),
 *             y = near plane of a perspective tile (spot), 0 if orthographic (cascade),
 *             z = tan of a spot's half field of view,
 *             w = the slope an orthographic tile's receiver plane takes at most, in depth per uv
 */
struct alignas(16) Shadow2DGPU {
    glm::mat4 lightVP = glm::mat4(1.0f);
    glm::vec4 atlas   = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
    glm::vec4 params  = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
    glm::vec4 shape   = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);

    /**
     * @brief An orthographic tile: a cascade's sun layer or movers' tile, or a capture's one map.
     *
     * @param lightVP World -> the tile's clip space.
     * @param texel   World size of one of its texels.
     * @param width   World width it spans.
     * @param depth   World depth its 0..1 spans.
     * @param filter  params.w: 1 for the filter over one compare.
     * @return The tile, its atlas the whole map until its caller places it.
     */
    static Shadow2DGPU orthographic(
        const glm::mat4& lightVP,
        float texel,
        float width,
        float depth,
        float filter
    ) {
        Shadow2DGPU tile;
        tile.lightVP = lightVP;
        tile.params  = glm::vec4(Light::SHADOW_BIAS, texel, depth, filter);
        tile.shape   = glm::vec4(Light::SHADOW_NORMAL_BIAS, 0.0f, 0.0f, MAX_RECEIVER_SLOPE * width / depth);
        return tile;
    }
};

/**
 * @brief One cube shadow caster (std140) - a point light.
 *
 *   posRange : xyz = light world position, w = range, the faces' far plane
 *   params   : x = Light::SHADOW_BIAS and z = Light::SHADOW_NORMAL_BIAS, both in the cube's
 *              texels at the receiver; y = the faces' near plane
 */
struct alignas(16) ShadowCubeGPU {
    glm::vec4 posRange = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    glm::vec4 params   = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
};

/**
 * @brief The ShadowBlock UBO, as shaders/opengl/include/shadows.glsl reads it in std140.
 */
struct alignas(16) ShadowUBOData {
    glm::vec4     cascadeSplits = glm::vec4(0.0f);   ///< How far from the eye each cascade reaches.
    int           csmBase       = -1;                ///< The first s2d slot of the sun's movers' tiles, one a cascade.
    int           csmCount      = 0;                 ///< How many s2d slots from csmBase are the sun's.
    int           layerCount    = 0;                 ///< How many of `layers` are read.
    int           moverCount    = 0;                 ///< How many of the sun's s2d slots are read.
    int           viewmodelSlot = -1;                ///< The s2d slot that a viewmodel reads in place of the movers' tiles, -1 for none.
    Shadow2DGPU   layers[NUM_CASCADES]{};            ///< What is fixed under the sun, a layer a cascade.
    Shadow2DGPU   s2d [SHADOW_TILES_2D]{};           ///< The sun's movers' tiles, the spots' and the viewmodel's; a light carries its slot in GpuLight.spot.w.
    ShadowCubeGPU scube[MAX_SHADOW_CASTERS_CUBE]{};  ///< The point lights' cubes.
};

} // namespace Vkm::Engine
