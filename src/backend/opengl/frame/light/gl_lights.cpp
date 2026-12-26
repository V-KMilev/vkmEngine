#include "frame/light/gl_lights.h"
#include "frame/light/gl_shadow_shape.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"

#include "convention/gl_bindings.h"
#include "storage/light/gl_light_slots.h"
#include "system/render/data/light_data.h"

namespace Vkm::Engine {

GLLights::GLLights()  = default;
GLLights::~GLLights() = default;

void GLLights::update(
    const std::vector<LightData>& lights,
    LightSlots shadowSlots,
    bool forCapture,
    LightSlots lightmapChannels
) {
    LightsBuffer data{};

    const int count = static_cast<int>(std::min<size_t>(lights.size(), Config::MAX_LIGHTS));
    data.count = count;
    for (int i = 0; i < count; ++i) {
        const LightData& light = lights[i];
        GpuLight& gpu = data.lights[i];

        gpu.position = glm::vec4(light.position, static_cast<float>(light.type));
        const float shine = !forCapture ? light.intensity * light.wave
            : !light.inCaptures     ? 0.0f
            : light.intensity * light.captureShare;
        gpu.color     = glm::vec4(light.color, shine);
        gpu.direction = glm::vec4(light.direction, light.radius);
        // w: the light's shadow slot, or -1: a directional's cascade base, a spot's tile, a point's cube.
        const float cosInner  = std::cos(light.innerConeAngle);
        const float cosOuter  = std::cos(light.outerConeAngle);
        const float coneScale = 1.0f / std::max(cosInner - cosOuter, glm::epsilon<float>());
        const float discTan   = light.type == LightType::Directional ? std::tan(light.sourceRadius) : 0.0f;
        gpu.spot      = glm::vec4(
            coneScale,
            -cosOuter * coneScale,
            discTan,
            static_cast<float>(shadowSlots[static_cast<uint32_t>(i)])
        );
        // z: a point or spot's emitter radius in meters, for its highlight alone (sphereLobe).
        const bool  sphere  = light.type == LightType::Point || light.type == LightType::Spot;
        const float channel = static_cast<float>(lightmapChannels[static_cast<uint32_t>(i)]);
        gpu.bake = glm::vec4(
            channel,
            forCapture || spotCastsThroughCube(light) ? 1.0f : 0.0f,
            sphere ? light.sourceRadius : 0.0f,
            sphere ? shadowRange(light) : 0.0f
        );
    }

    // Only the lights in use are sent: the shaders stop at count.
    const size_t activeSize = offsetof(LightsBuffer, lights) + sizeof(GpuLight) * count;
    m_block.sendPrefix(data, activeSize);
    m_block.bind(GL_SHADER_STORAGE_BUFFER, GLBindings::SSBOBindingPoints::LIGHTS);
}

} // namespace Vkm::Engine
