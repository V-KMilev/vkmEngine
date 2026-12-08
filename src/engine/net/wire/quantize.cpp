#define VKM_LOG_CATEGORY "NET"

#include "net/wire/quantize.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "vkm_log/logger.h"
#include "vkm_network/quantize.h"

namespace Vkm::Engine::Quantize {

namespace {

const uint32_t POSITION_BITS = Network::fixedBits(WORLD_EXTENT * 2.0f, POSITION_STEP);  ///< The fewest bits that hold a position anywhere in the world.

// Once a run, as a body that is out of range stays so.
struct Told {
    std::atomic<bool> outside{false};
    std::atomic<bool> noNumber{false};
};

float limitTo(float most, float value, const char* what, Told& told) {
    if (!std::isfinite(value)) {
        if (!told.noNumber.exchange(true)) {
            LOG_WARNING("A replicated %s is %g; it travels as zero", what, static_cast<double>(value));
        }
        return 0.0f;
    }
    const float held = std::min(std::max(value, -most), most);
    if (held != value && !told.outside.exchange(true)) {
        LOG_WARNING(
            "A replicated %s, %g, is outside the +/-%g the wire carries; it travels as the nearer",
            what,
            static_cast<double>(value),
            static_cast<double>(most)
        );
    }
    return held;
}

} // namespace

void writePosition(Network::BitWriter& out, float value) {
    static Told s_told;
    const float held = limitTo(WORLD_EXTENT, value, "coordinate in meters", s_told);
    out.writeBits(Network::toFixed(held, -WORLD_EXTENT, POSITION_STEP, POSITION_BITS), POSITION_BITS);
}

float readPosition(Network::BitReader& in) {
    // The bits can hold a little more than the world, so a corrupt packet can say a position past WORLD_EXTENT.
    const float decoded = Network::fromFixed(in.readBits(POSITION_BITS), -WORLD_EXTENT, POSITION_STEP);
    return std::min(std::max(decoded, -WORLD_EXTENT), WORLD_EXTENT);
}

void writeRotation(Network::BitWriter& out, const glm::quat& value) {
    Network::writeRotation(out, value, ROTATION_BITS);
}

glm::quat readRotation(Network::BitReader& in) {
    return Network::readRotation(in, ROTATION_BITS);
}

void writeVelocity(Network::BitWriter& out, const glm::vec3& value) {
    static Told s_told;
    const uint32_t none = Network::toSigned(0.0f, MAX_SPEED, VELOCITY_BITS);
    uint32_t codes[3];
    for (int axis = 0; axis < 3; ++axis) {
        const float held = limitTo(MAX_SPEED, value[axis], "speed in meters or radians a second", s_told);
        codes[axis] = Network::toSigned(held, MAX_SPEED, VELOCITY_BITS);
    }
    const bool moves = codes[0] != none || codes[1] != none || codes[2] != none;
    out.writeBool(moves);
    if (!moves) return;
    for (const uint32_t code : codes) out.writeBits(code, VELOCITY_BITS);
}

glm::vec3 readVelocity(Network::BitReader& in) {
    glm::vec3 value(0.0f);
    if (!in.readBool()) return value;
    for (int axis = 0; axis < 3; ++axis) {
        value[axis] = Network::fromSigned(in.readBits(VELOCITY_BITS), MAX_SPEED, VELOCITY_BITS);
    }
    return value;
}

} // namespace Vkm::Engine::Quantize
