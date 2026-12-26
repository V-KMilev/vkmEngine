#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"

#include "storage/light/gl_light_slots.h"
#include "system/render/render_limits.h"

namespace Vkm::Engine {

struct LightData;

/**
 * @brief One light as Light in shaders/opengl/include/lights.glsl reads it, in std430.
 *
 * Every field is a vec4, as some drivers pack a scalar after a vec3 wrongly.
 *
 *  - position:  xyz = world position,  w = type (encoded as float)
 *  - color:     xyz = RGB,             w = intensity
 *  - direction: xyz = world direction, w = attenuation radius
 *  - spot:      xy = the cone as a scale and offset on cos(angle to the axis):
 *               x = 1 / (cos inner - cos outer), y = -cos outer * x;
 *               z = tan of LightData::sourceRadius (directional; 0 otherwise),
 *               w = shadowSlot (-1 = no shadow): a cube's for a spot that casts through one
 *  - bake:      x = the lightmap mask channel its shadow on fixed meshes is read from, -1 for
 *               none (GLLightmaps); y = 1 for a spot that casts through a cube
 *               (spotCastsThroughCube, and every spot in a capture); z = sourceRadius
 *               (Point/Spot; 0 otherwise); w = its maps' far plane (shadowRange; Point/Spot)
 */
struct GpuLight {
    glm::vec4 position;
    glm::vec4 color;
    glm::vec4 direction;
    glm::vec4 spot;
    glm::vec4 bake;
};

struct LightsBuffer {
    int      count;
    int      pad0, pad1, pad2;
    GpuLight lights[Config::MAX_LIGHTS];
};

/**
 * @brief The frame's lights, as the LightsBlock SSBO.
 *
 * Lights past Config::MAX_LIGHTS are dropped.
 */
class GLLights {
    public:
        GLLights();
        ~GLLights();

        GLLights(const GLLights& other) = delete;
        GLLights& operator=(const GLLights& other) = delete;

        GLLights(GLLights && other) = delete;
        GLLights& operator=(GLLights && other) = delete;

    public:
        /**
         * @brief Upload the frame's light list, tagging each with its shadow slot.
         *
         * @param lights       The frame's lights, capped at Config::MAX_LIGHTS.
         * @param shadowSlots  Each light's slot in the shadow atlas; default for none.
         * @param steady       For a capture: a flickering light shines steady, and one not in captures (LightData::inCaptures) shines nothing but keeps its place.
         * @param maskChannels Each light's lightmap mask channel (GLLightmaps::channels); default for none.
         */
        void update(
            const std::vector<LightData>& lights,
            LightSlots shadowSlots = {},
            LightSlots maskChannels = {}
            bool forCapture = false,
        );

    private:
        Vkm::OpenGL::Block<LightsBuffer> m_block{"lights"};
};

} // namespace Vkm::Engine
