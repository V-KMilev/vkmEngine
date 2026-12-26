#define VKM_LOG_CATEGORY "NET"

#include "net/wire/codecs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"

#include "base/container/slot_allocator.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/schema.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t SPAWN_SLOT_COUNT_BITS = bitsFor(NET_SPAWN_MAX_SLOTS);       ///< For how many slots a spawn names.
constexpr uint32_t SPAWN_SLOT_BITS       = SlotAllocator::CLAIMED_INDEX_BITS;  ///< They hold every slot a client makes.
constexpr uint32_t STANCE_BITS           = bitsFor(static_cast<uint32_t>(Stance::Count) - 1);

template<typename... T>
struct NetTypes {
    static void replicate() { (NetSchema::replicate<T>(), ...); }

    static bool names(std::string_view name) { return ((name == Reflect::Traits<T>::NAME) || ...); }
};

// In their order on the wire.
using EngineNetTypes = NetTypes<Transform, Rigidbody, CharacterController, Ragdoll, NetSpawn, NetJumps>;

bool isUnitScale(const glm::vec3& scale) {
    return glm::all(glm::epsilonEqual(scale, glm::vec3(1.0f), glm::epsilon<float>()));
}

} // namespace

glm::vec3 netScale(const glm::vec3& scale) {
    if (!std::isfinite(scale.x) || !std::isfinite(scale.y) || !std::isfinite(scale.z)) {
        return glm::vec3(1.0f);
    }
    return glm::clamp(scale, glm::vec3(-NET_MAX_SCALE), glm::vec3(NET_MAX_SCALE));
}

void netCopyExact(Transform& held, const Transform& incoming) {
    held.scale = incoming.scale;
}

void netEncode(const Transform& value, Network::BitWriter& out) {
    Quantize::writePosition(out, value.position.x);
    Quantize::writePosition(out, value.position.y);
    Quantize::writePosition(out, value.position.z);
    Quantize::writeRotation(out, value.rotation);

    const glm::vec3 scale = netScale(value.scale);
    const bool scaled     = !isUnitScale(scale);
    out.writeBool(scaled);
    if (scaled) {
        out.writeF32(scale.x);
        out.writeF32(scale.y);
        out.writeF32(scale.z);
    }
}

void netDecode(Transform& value, Network::BitReader& in) {
    value.position.x = Quantize::readPosition(in);
    value.position.y = Quantize::readPosition(in);
    value.position.z = Quantize::readPosition(in);
    value.rotation   = Quantize::readRotation(in);

    // Each read is a statement of its own, as C++ does not define the order in which arguments are evaluated.
    value.scale = glm::vec3(1.0f);
    if (in.readBool()) {
        const float x = in.readF32();
        const float y = in.readF32();
        const float z = in.readF32();

        // Not quantized, so nothing else limits it.
        value.scale = netScale(glm::vec3(x, y, z));
    }
}

void netEncode(const Rigidbody& value, Network::BitWriter& out) {
    Quantize::writeVelocity(out, value.linearVelocity);
    Quantize::writeVelocity(out, value.angularVelocity);
    out.writeBool(value.sleeping);
    out.writeU8(value.teleports);
    out.writeBool(value.teleportFacing.has_value());
    if (value.teleportFacing) Quantize::writeRotation(out, *value.teleportFacing);
}

void netDecode(Rigidbody& value, Network::BitReader& in) {
    value.linearVelocity  = Quantize::readVelocity(in);
    value.tickVelocity    = value.linearVelocity;
    value.angularVelocity = Quantize::readVelocity(in);
    value.sleeping        = in.readBool();
    value.teleports       = in.readU8();
    value.teleportFacing.reset();
    if (in.readBool()) value.teleportFacing = Quantize::readRotation(in);
}

void netEncode(const CharacterController& value, Network::BitWriter& out) {
    out.writeBool(value.grounded);
    out.writeBool(value.jumping);
    out.writeBool(value.airborne);
    netEncodePosture(value, out);
    if (value.coasting()) Quantize::writeVelocity(out, value.coastVelocity);
}

void netDecode(CharacterController& value, Network::BitReader& in) {
    value.grounded = in.readBool();
    value.jumping  = in.readBool();
    value.airborne = in.readBool();
    const uint32_t stance = in.readBits(STANCE_BITS);
    if (stance < static_cast<uint32_t>(Stance::Count)) {
        value.stance = static_cast<Stance>(stance);
    } else {
        LOG_WARNING(
            "CharacterController: the wire names stance %u, which this build lacks; the stance held stays",
            stance
        );
    }
    value.coastVelocity = in.readBool() ? Quantize::readVelocity(in) : glm::vec3(0.0f);
}

void netEncodePosture(const CharacterController& value, Network::BitWriter& out) {
    out.writeBits(static_cast<uint32_t>(value.stance), STANCE_BITS);
    out.writeBool(value.coasting());
}

void netEncode(const Ragdoll& value, Network::BitWriter& out) {
    out.writeBool(value.active);
}

void netDecode(Ragdoll& value, Network::BitReader& in) {
    value.active = in.readBool();
}

void netEncode(const NetJumps& value, Network::BitWriter& out) {
    out.writeU8(value.count);
}

void netDecode(NetJumps& value, Network::BitReader& in) {
    value.count = in.readU8();
}

bool isSayable(const NetSpawn& spawn) {
    if (!isProjectJsonPath(spawn.prefab)) return false;

    const Transform& at = spawn.at;
    const float values[10] = {
        at.position.x,
        at.position.y,
        at.position.z,
        at.rotation.w,
        at.rotation.x,
        at.rotation.y,
        at.rotation.z,
        at.scale.x,
        at.scale.y,
        at.scale.z
    };
    // A NaN in a Transform spreads to everything computed from it.
    for (const float value : values) {
        if (!std::isfinite(value)) return false;
    }
    // Refused and not clamped, or the server and the client would build at different scales.
    if (glm::any(glm::greaterThan(glm::abs(at.scale), glm::vec3(NET_MAX_SCALE)))) return false;

    // It is not normalized, so that both ends have the same bits.
    if (glm::length(at.rotation) < glm::epsilon<float>()) return false;

    // Each slot must be one that a client can make, and not the null slot.
    if (spawn.slots.size() > NET_SPAWN_MAX_SLOTS) return false;
    return std::all_of(spawn.slots.begin(), spawn.slots.end(), [](const auto& entry) {
        return entry.second != 0 && entry.second <= SlotAllocator::MAX_CLAIMED_INDEX;
    });
}

void netEncode(const NetSpawn& value, Network::BitWriter& out) {
    const bool sayable = isSayable(value);
    writeProjectPath(sayable ? std::string_view(value.prefab) : std::string_view{}, out);
    out.writeU32(value.fingerprint);

    out.writeF32(value.at.position.x);
    out.writeF32(value.at.position.y);
    out.writeF32(value.at.position.z);
    out.writeF32(value.at.rotation.w);
    out.writeF32(value.at.rotation.x);
    out.writeF32(value.at.rotation.y);
    out.writeF32(value.at.rotation.z);
    out.writeF32(value.at.scale.x);
    out.writeF32(value.at.scale.y);
    out.writeF32(value.at.scale.z);

    out.writeBits(sayable ? static_cast<uint32_t>(value.slots.size()) : 0u, SPAWN_SLOT_COUNT_BITS);
    if (!sayable) return;
    for (const auto& [uid, slot] : value.slots) {
        out.writeBits(uid, 32);
        out.writeBits(slot, SPAWN_SLOT_BITS);
    }
}

void netDecode(NetSpawn& value, Network::BitReader& in) {
    // Every field is read even when the spawn is refused, so that what follows it is read from the right place.
    std::string prefab = readProjectPath(in);
    const uint32_t fingerprint = in.readU32();

    // Read in a loop, as C++ does not define the order in which arguments are evaluated.
    float values[10];
    for (float& read : values) read = in.readF32();

    Prefab::BuiltSlots slots;
    const uint32_t count = in.readBits(SPAWN_SLOT_COUNT_BITS);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t uid = in.readBits(32);
        slots[uid] = in.readBits(SPAWN_SLOT_BITS);
    }

    NetSpawn said;
    said.prefab      = std::move(prefab);
    said.at.position = glm::vec3(values[0], values[1], values[2]);
    said.at.rotation = glm::quat(values[3], values[4], values[5], values[6]);
    said.at.scale    = glm::vec3(values[7], values[8], values[9]);
    said.slots       = std::move(slots);
    said.fingerprint = fingerprint;

    // A refused spawn is left empty.
    value = NetSpawn{};
    if (in.failed() || !isSayable(said)) return;
    value = std::move(said);
}

void registerEngineNetTypes() {
    EngineNetTypes::replicate();
}

bool isEngineNetType(const NetType& type) {
    return EngineNetTypes::names(type.name);
}

} // namespace Vkm::Engine
