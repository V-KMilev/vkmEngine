#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "ecs/entity.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

class NetNames;
class NetSilenceMap;
class Scene;

/**
 * @brief What one client is known to have, so that the next snapshot can leave it out. A component is sent, always whole, when its encoded bytes differ from those the client has confirmed.
 *
 * What was sent does not count until it is acknowledged, or the contents of a lost packet would never be sent again.
 */
class NetBaseline {
    public:
        /// One component of one entity, as the client last confirmed it.
        struct Confirmed {
            std::vector<uint8_t> bytes;
            uint64_t             order  = 0;      ///< The snapshot that said so (Pending::order).
            bool                 held   = false;  ///< The client has the component.
            bool                 folded = false;  ///< Any change is confirmed, a removal included.
        };

        /// What a snapshot said, kept until it is acknowledged.
        struct Pending {
            struct Change {
                EntityId             entity;           ///< The entity it described, as its slot can be used again.
                uint32_t             slot    = 0;
                uint32_t             type    = 0;
                std::vector<uint8_t> bytes;
                bool                 removed = false;  ///< The snapshot said that the component is gone.
            };

            uint16_t              sequence = 0;
            uint64_t              order    = 0;  ///< Its place among the snapshots of this baseline. Unlike the sequence it never wraps.
            std::vector<Change>   changes;
            std::vector<EntityId> forgotten;     ///< The entities it reported as gone.
        };

    public:
        /// Wait for the acknowledgement of a snapshot until @p reach newer ones have gone, one at the least. Then what it said is said again.
        explicit NetBaseline(uint32_t reach) : m_reach(reach) {}
        ~NetBaseline() = default;

        NetBaseline(const NetBaseline& other) = delete;
        NetBaseline& operator=(const NetBaseline& other) = delete;

        NetBaseline(NetBaseline && other) = delete;
        NetBaseline& operator=(NetBaseline && other) = delete;

    public:
        /**
         * @brief Find what is confirmed for a component.
         *
         * @param entity By the entity and not by its slot, which can be used again.
         * @param type   The component's index in the schema.
         * @return The confirmed component, or null when the client is not known to have it.
         */
        const Confirmed* find(EntityId entity, uint32_t type) const;

        /// Keep what a snapshot said until it is confirmed, and give up on those before it that are too old to be.
        void recordPending(Pending && pending);

        /**
         * @brief Note that the client already has an entity, from the world it loaded. None of its components is confirmed, but the client is told when it is gone.
         *
         * @param entity An entity of the world as it was loaded.
         */
        void seed(EntityId entity) { m_entities.try_emplace(entity.slot(), EntityRecord{entity, 0, {}}); }

        /**
         * @brief Count what a snapshot said as confirmed, except where something newer is confirmed already.
         *
         * @param sequence Of the acknowledged snapshot. One that is not pending is ignored.
         */
        void confirm(uint16_t sequence);

        /**
         * @brief List the entities that the client has and that are no longer alive. Each is reported until the client confirms it.
         *
         * @param scene The world, which says what is still alive.
         * @param out   Filled with the entities, ascending by slot.
         */
        void gatherLost(const Scene& scene, std::vector<EntityId>& out) const;

        /**
         * @brief Forget every entity and every unconfirmed snapshot, for a new world. That uses the same slots and generations.
         */
        void clear() {
            m_entities.clear();
            m_vacated.clear();
            m_pending.clear();
        }

        /// The order (Pending::order) that the next recorded snapshot gets.
        uint64_t nextOrder() const { return m_recorded + 1; }

    private:
        struct EntityRecord {
            EntityId               entity;      ///< The entity that the components belong to.
            uint64_t               seated = 0;  ///< The snapshot that first confirmed it (Pending::order).
            std::vector<Confirmed> components;
        };

    private:
        std::unordered_map<uint32_t, EntityRecord> m_entities;
        std::unordered_map<uint32_t, uint64_t>     m_vacated;       ///< The slots confirmed as emptied, each with the snapshot that said so (Pending::order).
        std::vector<Pending>                       m_pending;       ///< Oldest first.
        uint32_t                                   m_reach;
        uint64_t                                   m_recorded = 0;  ///< Snapshots recorded so far.
};

/**
 * @brief How much of the world one snapshot may describe. What does not fit moves up in the line with each snapshot until it is sent.
 */
struct NetBudget {
    uint32_t bytes = static_cast<uint32_t>(Network::MAX_PAYLOAD);  ///< Of the body of one snapshot: what its headers leave of a datagram.

    EntityId owner;  ///< The entity the client drives, which is chosen before all others. It is left out only when it would not fit even as the first one.
};

/**
 * @brief What one snapshot holds, for the session's status line.
 */
struct NetSnapshotStats {
    uint32_t entitiesConsidered = 0;      ///< All entities in the world.
    uint32_t entitiesWritten    = 0;      ///< Described by the snapshot.
    uint32_t componentsWritten  = 0;      ///< Written for them.
    uint32_t entitiesDeferred   = 0;      ///< Left out for now, for lack of room.
    uint32_t entitiesLost       = 0;      ///< Reported as gone: the client has them and the scene does not.
    uint32_t bytesWritten       = 0;      ///< The body's size, headers excluded.
    uint32_t oversized          = 0;      ///< One bit for each type of the schema that took more than MAX_COMPONENT_BYTES on some entity, and was left out there.
    uint32_t entitiesUnmade     = 0;      ///< Left out because their slot is past SlotAllocator::MAX_CLAIMED_INDEX, which no client makes.
    bool     ownerTooLarge      = false;  ///< The client's own entity is larger than a snapshot can carry. It is left out, and counted as deferred.
};

/**
 * @brief Write the part of a world that a client does not have yet. An entity that is kept off the wire is described by its NetSpawn alone, if it has one.
 *
 * When @p out overflows, nothing is kept as pending.
 *
 * @param scene    The server's world.
 * @param silence  What stays off the wire, worked out once for the round.
 * @param sequence Of the packet that carries the snapshot, by which it is confirmed.
 * @param budget   How large the body may be, and which entity is the client's own.
 * @param baseline What the client has. It gets a pending record of what this snapshot said.
 * @param out      The packet, appended to.
 * @return What was written.
 */
NetSnapshotStats writeSnapshot(
    const Scene& scene,
    const NetSilenceMap& silence,
    uint16_t sequence,
    const NetBudget& budget,
    NetBaseline& baseline,
    Network::BitWriter& out
);

/**
 * @brief Apply the body of a snapshot to a world.
 *
 * @param scene   The world the body is applied to.
 * @param in      The packet, at the start of the body.
 * @param names   Which entity each of the server's slots names here. It makes those this end does not have yet.
 * @param touched When given, the entities this snapshot described are added to it.
 * @param lost    When given, the entities it reported gone are added to it, before they are destroyed.
 * @return False when the body is malformed. What was applied before the fault stays, and the caller must refuse the payload.
 */
bool readSnapshot(
    Scene& scene,
    Network::BitReader& in,
    NetNames& names,
    std::vector<EntityId>* touched = nullptr,
    std::vector<EntityId>* lost = nullptr
);

} // namespace Vkm::Engine
