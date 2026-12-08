#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_network/bit_stream.h"
#include "vkm_physics/body.h"
#include "vkm_physics/part.h"

#include "io/project/tick_rate.h"

namespace Vkm::Engine {

/// The fewest bits that hold every number up to @p most.
constexpr uint32_t bitsFor(uint32_t most) {
    uint32_t bits = 0;
    for (; most > 0; most >>= 1) ++bits;
    return bits;
}

constexpr uint32_t NET_AXIS_BITS = 8;  ///< For one axis in a command (Network::toSigned).

} // namespace Vkm::Engine

namespace Vkm::Engine::Quantize {

constexpr float POSITION_STEP = 0.001f;  ///< The step of a replicated position, in meters.

constexpr float WORLD_EXTENT = Physics::MAX_EXTENT;  ///< The largest replicated coordinate, to both sides of the origin: the size of the physics' world.

constexpr uint32_t ROTATION_BITS = 11;  ///< For each of the three smallest components of a rotation.

constexpr uint32_t ROTATION_FIELD_BITS = 2 + 3 * ROTATION_BITS;  ///< For a whole rotation.

constexpr float MAX_SPEED = Physics::MAX_SPEED;  ///< The largest component of a replicated velocity either way, in meters or radians a second: the most the physics gives a body.

constexpr float VELOCITY_STEP = POSITION_STEP * static_cast<float>(Config::MIN_TICK_RATE);  ///< The widest step of a replicated velocity. Over one tick, however long, it moves a body by a step of its position at the most.

constexpr uint32_t VELOCITY_BITS = 1 + bitsFor(static_cast<uint32_t>(MAX_SPEED / VELOCITY_STEP) + 1);  ///< For one component of a velocity, its sign included.

/**
 * @brief Write one coordinate.
 *
 * One past WORLD_EXTENT is clamped and one that is not finite is written as zero, and each is logged once a run.
 *
 * @param out   The packet, which gets as many bits as WORLD_EXTENT needs at POSITION_STEP.
 * @param value In meters.
 */
void writePosition(Network::BitWriter& out, float value);

/// Read back what writePosition() wrote, limited to the same range.
float readPosition(Network::BitReader& in);

/**
 * @brief Write a rotation as its three smallest components.
 *
 * @param out   The packet, which gets two bits that say which component is left out, and then the other three.
 * @param value Normalized before it is written.
 */
void writeRotation(Network::BitWriter& out, const glm::quat& value);

/// Read back what writeRotation() wrote, normalized.
glm::quat readRotation(Network::BitReader& in);

/**
 * @brief Write a velocity or a spin.
 *
 * A component past MAX_SPEED is clamped and one that is not finite is written as zero, and each is logged once a run.
 *
 * @param out   The packet, which gets one bit for a velocity that rounds to none, and otherwise that bit and the three components.
 * @param value In meters or radians a second.
 */
void writeVelocity(Network::BitWriter& out, const glm::vec3& value);

/**
 * @brief Read back what writeVelocity() wrote.
 *
 * No velocity is read as exactly zero.
 */
glm::vec3 readVelocity(Network::BitReader& in);

} // namespace Vkm::Engine::Quantize
