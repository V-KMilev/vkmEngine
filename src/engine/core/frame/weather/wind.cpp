#include "core/frame/weather/wind.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

namespace Vkm::Engine {

namespace {

// Each length is about half the one before, and the directions lie evenly round, so that no wind finds the pattern in rows.
struct GustWave {
    float length;   // In meters.
    float degrees;
    float height;
};

constexpr std::array<GustWave, Wind::GUST_WAVES> WAVES{{
    {47.0f, 20.0f,  0.4f},
    {23.0f, 110.0f, 0.3f},
    {11.0f, 65.0f,  0.2f},
    {5.0f,  155.0f, 0.1f}
}};

} // namespace

std::array<glm::vec4, Wind::GUST_WAVES> Wind::gustWaves() const {
    std::array<glm::vec4, GUST_WAVES> waves;
    for (size_t i = 0; i < GUST_WAVES; ++i) {
        const double angle  = glm::radians(static_cast<double>(WAVES[i].degrees));
        const double number = glm::two_pi<double>() / static_cast<double>(WAVES[i].length);
        const glm::dvec2 vector = number * glm::dvec2(std::cos(angle), std::sin(angle));
        const double phase = std::remainder(glm::dot(vector, travel), glm::two_pi<double>());
        waves[i] = glm::vec4(vector, phase, WAVES[i].height);
    }
    return waves;
}

glm::vec2 Wind::at(const glm::vec2& point) const {
    float gust = 0.0f;
    for (const glm::vec4& wave : gustWaves()) gust += wave.w * std::sin(glm::dot(glm::vec2(wave), point) - wave.z);
    return velocity * (1.0f + gusts * gust);
}

float Wind::strength() const {
    return std::min(glm::dot(velocity, velocity) / (HARDEST * HARDEST), 1.0f);
}

Math::AABB Wind::roomToSway(const Math::AABB& box, const glm::mat4& model, float sway) {
    const float foot   = model[3].y;
    const float height = box.max.y - foot;
    if (sway <= 0.0f || height <= 0.0f) return box;
    const float lean  = sway * std::sqrt(height) * (MOST + FLUTTER);
    const float reach = height * lean / std::sqrt(1.0f + lean * lean);
    return {{box.min.x - reach, std::min(box.min.y, foot), box.min.z - reach}, {box.max.x + reach, box.max.y, box.max.z + reach}};
}

} // namespace Vkm::Engine
