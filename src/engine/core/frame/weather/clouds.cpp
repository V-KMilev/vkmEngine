#include "core/frame/weather/clouds.h"

#include <cmath>

#include <glm/gtc/constants.hpp>

namespace Vkm::Engine {

float Clouds::closed() const {
    return glm::smoothstep(0.75f, 1.0f, cover);
}

float Clouds::shade() const {
    return glm::mix(THROUGH, 0.0f, closed());
}

float Clouds::sunlight() const {
    // The ground that lies in the light between them, fitted to cloudShade (shaders/opengl/include/clouds.glsl) within 0.02 at every cover.
    const float gaps = (1.0f - glm::smoothstep(0.24f, 1.16f, cover)) * std::pow(1.0f - closed(), 6.0f);
    return glm::mix(shade(), 1.0f, gaps);
}

} // namespace Vkm::Engine
