#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "base/fnv1a.h"
#include "base/reflect/reflect.h"
#include "ecs/entity.h"
#include "ecs/scene.h"
#include "io/scene/entity_mapping.h"
#include "net/player_id.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace Detail {

/**
 * @brief The number that a message of type T begins with, from the type's name and its fields.
 *
 * So the bytes of another type, or of a build in which T has other fields, are not read as a T.
 */
template<typename T>
uint32_t messageKind() {
    static_assert(Reflect::IS_REFLECTED<T>, "a message is sent field by field: give its type a reflect block");
    static const uint32_t s_kind = [] {
        std::string said = Reflect::Traits<T>::NAME;
        layoutOfKind<T>(said);
        return fnv1a32(said);
    }();
    return s_kind;
}

/**
 * @brief Write a message as PlayerMessageEvent::as() reads it.
 *
 * @param name Gives the server's slot of an EntityId.
 * @return The bytes, or none when it is too large, which is logged.
 */
template<typename T>
std::vector<uint8_t> encodeMessage(const T& message, const EntityNamer& name) {
    std::vector<uint8_t> bytes;
    Network::BitWriter out(bytes, Network::MAX_MESSAGE_BYTES);
    out.writeU32(messageKind<T>());
    encodeField(message, out, name);
    if (!out.overflowed()) return bytes;

    LOG_ERROR_C(
        "NET",
        "Cannot send a %s: it takes more than the %zu bytes of a message",
        Reflect::Traits<T>::NAME,
        Network::MAX_MESSAGE_BYTES
    );
    return {};
}

} // namespace Detail

/**
 * @brief A message that a player sent with GameNet::send, on the server or on this end itself when it plays offline.
 *
 * Each is delivered once, in the order its player sent it.
 */
struct PlayerMessageEvent {
    PlayerId             player = NO_PLAYER;  ///< Offline it is this end's own player, or NO_PLAYER when the game seated none.
    EntityId             entity;              ///< The entity that player drives, or none when nobody is seated.
    std::vector<uint8_t> bytes;               ///< Any bytes at all, as a player can run a program of its own. as() reads them.
    const Scene*         scene  = nullptr;    ///< The world that holds the entities the message names.

    /**
     * @brief Read the message as the T that was sent.
     *
     * What the fields mean is for the game to check: a number can be out of its range, and an entity can be one that the player may not touch.
     *
     * @tparam T A reflected struct with a default constructor.
     * @return Nothing when it is a message of another type, or no whole T: bytes are missing or left over, or a field holds an unknown enum value, a number that is not finite or text that is not UTF-8. An EntityId is the server's own entity. For one that is gone it is none, or an entity made since in its slot.
     */
    template<typename T>
    std::optional<T> as() const {
        Network::BitReader in(bytes.data(), bytes.size());
        if (in.readU32() != Detail::messageKind<T>()) return {};
        auto bySlot = [this](uint32_t slot) { return scene->liveAt(slot); };
        T message{};
        const bool valid = Detail::decodeField(message, in, EntityResolver(bySlot));
        if (!valid || in.failed() || in.byteCount() != bytes.size()) return {};
        return message;
    }
};

} // namespace Vkm::Engine
