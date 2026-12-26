#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include <glm/glm.hpp>

#include "vkm_network/bit_stream.h"

#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/net/net_jumps.h"
#include "ecs/component/net/net_spawn.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

constexpr size_t NET_SPAWN_MAX_SLOTS = 32;  ///< The most entities below a spawned root whose slots a NetSpawn can name. A larger instance is sent without slots, and its entities can have other slots on a client.

/**
 * @brief Limit a scale to what the wire carries, so that a Transform has the same scale at both ends.
 *
 * @param scale A Transform's scale.
 * @return Clamped to NET_MAX_SCALE in both directions; one when it is not finite.
 */
glm::vec3 netScale(const glm::vec3& scale);

/**
 * @brief Take only the scale of @p incoming, for a pose that the wire cannot tell from the one this end has.
 *
 * The scale is the one part that travels exactly.
 *
 * @param held     The pose this end has.
 * @param incoming The pose the snapshot carried.
 */
void netCopyExact(Transform& held, const Transform& incoming);

/**
 * @brief How a Transform is written and read: the local one, with its scale only when that is not one.
 */
void netEncode(const Transform& value, Network::BitWriter& out);
void netDecode(Transform& value, Network::BitReader& in);

/**
 * @brief How a Rigidbody is written and read: only its velocities, whether it sleeps, how many times it jumped (Rigidbody::markTeleport), and the way it was last put to face (Rigidbody::teleportFacing).
 *
 * Every other property comes from the scene file at each end.
 */
void netEncode(const Rigidbody& value, Network::BitWriter& out);
void netDecode(Rigidbody& value, Network::BitReader& in);

/**
 * @brief How a CharacterController is written and read: only whether the character is grounded, jumping or airborne, its stance, and the speed it coasts at.
 *
 * An end that does not simulate it cannot work these out.
 */
void netEncode(const CharacterController& value, Network::BitWriter& out);
void netDecode(CharacterController& value, Network::BitReader& in);

/**
 * @brief The part of a CharacterController's wire form that its position does not give: its stance and whether it coasts.
 *
 * netEncode writes it after grounded, jumping and airborne, and NetClient compares its prediction with the server's on it. The coast's velocity is not compared, as a body's is not: the wire's rounding would replay it.
 */
void netEncodePosture(const CharacterController& value, Network::BitWriter& out);

/**
 * @brief How a Ragdoll is written and read: only whether it is active.
 */
void netEncode(const Ragdoll& value, Network::BitWriter& out);
void netDecode(Ragdoll& value, Network::BitReader& in);

/// How a NetJumps is written and read: its count.
void netEncode(const NetJumps& value, Network::BitWriter& out);
void netDecode(NetJumps& value, Network::BitReader& in);

/**
 * @brief Whether a spawn can be sent, and can be trusted when it arrives: its path is isProjectJsonPath(), its pose is finite with a rotation that is not zero and a scale within NET_MAX_SCALE, and a client can make each slot it names.
 *
 * @param spawn The path, the pose and the slots to check.
 * @return True when it can be sent and trusted.
 */
bool isSayable(const NetSpawn& spawn);

/**
 * @brief How a NetSpawn is written and read: the path of the prefab, its fingerprint, its exact pose, and the slots of its entities.
 *
 * A spawn that isSayable() refuses is read as one with no path, which builds nothing.
 */
void netEncode(const NetSpawn& value, Network::BitWriter& out);
void netDecode(NetSpawn& value, Network::BitReader& in);

/**
 * @brief Register everything the engine itself replicates.
 *
 * Call it on an empty schema, so that these types have the first indices on the wire.
 */
void registerEngineNetTypes();

/// Whether @p type is one of the engine's own (registerEngineNetTypes).
bool isEngineNetType(const NetType& type);

} // namespace Vkm::Engine
