#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"
#include "io/scene/entity_mapping.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

class NetSilenceMap;
class Scene;

inline constexpr uint32_t NET_NEVER = UINT32_MAX;  ///< For a server tick that has not come.

/**
 * @brief What the snapshots have said to one client, so that the next one can leave out what the client has for certain.
 *
 * A component is sent, always whole, until the client confirms a snapshot that said it as it is now, with nothing else said of it since, and found each entity that the component names (foundFrom()).
 *
 * A snapshot that is not confirmed may have come all the same. So until then the client may have what it said, and what was confirmed before it.
 */
class NetBaseline {
    public:
        /// One component of one entity, as the snapshots have said it.
        struct Told {
            enum class As : uint8_t {
                Nothing,  ///< Nothing is said of it.
                There,    ///< The entity has it.
                Gone,     ///< The entity does not have it.
            };

            std::vector<uint8_t> bytes;                ///< As last said, and empty for one that is gone.
            uint64_t             since     = 0;        ///< From this snapshot on, each that said anything of it said this (Pending::order).
            uint64_t             confirmed = 0;        ///< The newest snapshot that said anything of it and that the client confirmed, or 0 (Pending::order).
            As                   as = As::Nothing;

            /// Whether the client has it as last said for certain.
            bool settled() const { return as != As::Nothing && confirmed >= since; }
        };

        /// What a snapshot said, kept until it is acknowledged.
        struct Pending {
            struct Change {
                EntityId             entity;           ///< The entity it described, as its slot can be used again.
                uint32_t             type    = 0;
                std::vector<uint8_t> bytes;            ///< Taken over by recordPending().
                bool                 removed = false;  ///< The snapshot said that the component is gone.
            };

            uint16_t              sequence = 0;
            uint64_t              order    = 0;  ///< Its place among the snapshots of this baseline, from 1. Unlike the sequence it never wraps.
            std::vector<Change>   changes;
            std::vector<uint32_t> ended;         ///< The slots whose entity it reported as gone.
        };

        /// A slot whose entity the client may still have, and which is no longer alive.
        struct Lost {
            uint32_t slot  = 0;
            uint32_t since = NET_NEVER;  ///< The server tick from which on every snapshot says so beside the entity that is in the slot now, so that a client that heard one of them does not end that entity. NET_NEVER while the slot is empty.
        };

    public:
        /// Wait for the acknowledgement of a snapshot until @p reach newer ones have gone, one at the least.
        explicit NetBaseline(uint32_t reach) : m_reach(reach) {}
        ~NetBaseline() = default;

        NetBaseline(const NetBaseline& other) = delete;
        NetBaseline& operator=(const NetBaseline& other) = delete;

        NetBaseline(NetBaseline && other) = delete;
        NetBaseline& operator=(NetBaseline && other) = delete;

    public:
        /**
         * @brief Find what was said of a component.
         *
         * @param entity By the entity and not by its slot, which can be used again.
         * @param type   The component's index in the schema.
         * @return What was said, or null for nothing.
         */
        const Told* find(EntityId entity, uint32_t type) const;

        /**
         * @brief Whether the client may have a component of @p entity, so that it has to hear that the entity has none.
         *
         * @param entity  By the entity and not by its slot, which can be used again.
         * @param type    The component's index in the schema.
         * @param spawned The client builds the entity from a prefab, and so may have what the snapshots never said of it, as of an entity of the loaded world.
         * @return False when the client has none for certain.
         */
        bool mayHave(EntityId entity, uint32_t type, bool spawned) const;

        /**
         * @brief Whether the client has an entity from the world it loaded (seed()).
         *
         * @param entity By the entity and not by its slot, which can be used again.
         * @return False for what a snapshot has to make there.
         */
        bool isLoaded(EntityId entity) const;

        /**
         * @brief The newest snapshot that described an entity.
         *
         * @param entity By the entity and not by its slot, which can be used again.
         * @return Its Pending::order, or 0 when none described it yet.
         */
        uint64_t describedIn(EntityId entity) const;

        /**
         * @brief From which snapshot on a component that names an entity finds it at the client.
         *
         * @param named By the entity and not by its slot, which can be used again.
         * @return The first confirmed one that described it (Pending::order), or the largest number until there is one. 0 when there is nothing to wait for: the client has it from the world it loaded, or no snapshot describes it.
         */
        uint64_t foundFrom(EntityId named) const;

        /// Note what a snapshot says, and give up on the acknowledgement of those before it that are too old to get one.
        void recordPending(Pending && pending);

        /**
         * @brief Note that the client already has an entity, from the world it loaded.
         *
         * Nothing is said of it yet, but the client may have any of its components, and is told when the entity is gone.
         *
         * @param entity An entity of the world as it was loaded.
         */
        void seed(EntityId entity) { m_entities.try_emplace(entity.slot(), EntityRecord{entity, true}); }

        /**
         * @brief Count what a snapshot said as confirmed.
         *
         * @param sequence Of the acknowledged snapshot. One that is not pending is ignored.
         * @return Its Pending::order, or 0 for one that is not pending.
         */
        uint64_t confirm(uint16_t sequence);

        /// The Pending::order that the next snapshot gets.
        uint64_t nextOrder() const { return m_recorded + 1; }

        /**
         * @brief List the slots whose entity the client may have and that is no longer alive.
         *
         * Each is reported until the client confirms it.
         *
         * @param scene The world, which says what is still alive.
         * @param tick  The server tick of the snapshot that is to say it.
         * @param most  How many the snapshot says, the first of the list.
         * @param out   Filled with all of them, ascending by slot.
         */
        void gatherLost(const Scene& scene, uint32_t tick, size_t most, std::vector<Lost>& out);

        /**
         * @brief Forget every entity and every unconfirmed snapshot, for a new world.
         *
         * That uses the same slots and generations.
         */
        void clear() {
            m_entities.clear();
            m_pending.clear();
        }

    private:
        /// What the client may have in one slot.
        struct EntityRecord {
            EntityId          entity;                    ///< The one that is in the slot now, or none.
            bool              loaded      = false;       ///< The client has it from the world it loaded.
            uint64_t          describedIn = 0;           ///< The newest snapshot that described it, or 0 (Pending::order).
            uint64_t          foundFrom   = UINT64_MAX;  ///< The first confirmed one that did, or the largest number before there is one.
            std::vector<Told> components  = {};          ///< Of that one, by type.

            bool     ending  = false;       ///< The client may have one that was in the slot before.
            uint64_t endedIn = UINT64_MAX;  ///< The first snapshot that said so, or the largest number before one does (Pending::order). A client that confirms it or a later one that says so has none.
            uint32_t since   = NET_NEVER;   ///< See Lost::since.
        };

    private:
        std::unordered_map<uint32_t, EntityRecord> m_entities;              ///< By slot: those of the loaded world, and those that a snapshot described.
        std::vector<Pending>                       m_pending;               ///< Oldest first.
        uint32_t                                   m_reach;
        uint64_t                                   m_recorded = 0;          ///< Snapshots recorded so far.
        uint32_t                                   m_tick     = NET_NEVER;  ///< Of the newest snapshot.
};

/**
 * @brief How much of the world one snapshot may describe.
 *
 * What does not fit moves up in the line with each snapshot until it is sent, unless it is NetSnapshotStats::tooLarge.
 */
struct NetBudget {
    uint32_t bytes = static_cast<uint32_t>(Network::MAX_PAYLOAD);  ///< Of the body of one snapshot: what its headers leave of a datagram.

    EntityId owner;  ///< The entity the client drives, which is chosen before all others. It is left out only when it does not fit beside the ends reported.
};

/**
 * @brief What one snapshot holds, for the session's status line.
 */
struct NetSnapshotStats {
    uint32_t entitiesConsidered = 0;  ///< All entities in the world.
    uint32_t entitiesWritten    = 0;  ///< Described by the snapshot.
    uint32_t componentsWritten  = 0;  ///< Written for them.
    uint32_t entitiesDeferred   = 0;  ///< Left out for now, for lack of room or until the end of another one in its slot is heard of.
    uint32_t entitiesLost       = 0;  ///< Reported as gone: the client may have them and the scene does not.
    uint32_t bytesWritten       = 0;  ///< The body's size, headers excluded.
    uint32_t oversized          = 0;  ///< One bit for each type of the schema that took more than MAX_COMPONENT_BYTES on some entity, and was left out there.
    uint32_t entitiesUnmade     = 0;  ///< Left out because their slot is past SlotAllocator::MAX_CLAIMED_INDEX, which no client makes.
    EntityId tooLarge;                ///< One counted as deferred that is not sent while it is this large: it does not fit beside the client's own entity, which goes in each snapshot, or is that one and does not fit alone.
};

/**
 * @brief Write the part of a world that a client does not have yet.
 *
 * An entity that is kept off the wire is described by its NetSpawn alone, if it has one.
 *
 * When @p out overflows, nothing is kept as pending.
 *
 * @param scene    The server's world.
 * @param silence  What stays off the wire, worked out once for the round.
 * @param tick     The server tick it describes.
 * @param sequence Of the packet that carries the snapshot, by which it is confirmed.
 * @param budget   How large the body may be, and which entity is the client's own.
 * @param baseline What the client has. It gets a pending record of what this snapshot said.
 * @param out      The packet, appended to.
 * @return What was written.
 */
NetSnapshotStats writeSnapshot(
    const Scene& scene,
    const NetSilenceMap& silence,
    uint32_t tick,
    uint16_t sequence,
    const NetBudget& budget,
    NetBaseline& baseline,
    Network::BitWriter& out
);

/**
 * @brief What a client has to know of a snapshot as it arrives, before it is shown.
 */
struct NetSnapshotOutline {
    /// What it says of one entity.
    struct Described {
        uint32_t                 slot    = 0;  ///< The server's.
        uint32_t                 said    = 0;  ///< One bit for each type of the schema whose component it holds.
        uint32_t                 removed = 0;  ///< One bit for each type that this end may have and the entity does not.
        size_t                   from    = 0;  ///< The bit of the packet at which its components begin.
        std::optional<Transform> at;           ///< Where the entity is, when the snapshot says so.
        std::optional<uint8_t>   jumps;        ///< How often it was put somewhere else at once, when the snapshot says so (Rigidbody::teleports, NetJumps).
    };

    std::vector<uint32_t>    lost;       ///< The slots of the entities that are gone.
    std::vector<Described>   described;  ///< In the snapshot's order, which is by slot.
    std::vector<std::string> spawned;    ///< The prefabs it spawns.
};

/**
 * @brief Read the body of a snapshot whole, onto no world.
 *
 * What this accepts can be read by readDescribed() without a fault.
 *
 * @param in      The packet, at the start of the body.
 * @param heard   The server tick of the newest snapshot that this end has taken, or 0. An end is left out if that one said it beside the entity now in the slot.
 * @param outline Filled with what the body says.
 * @return False when the body is malformed. The caller must refuse the payload, and use nothing of it.
 */
bool outlineSnapshot(Network::BitReader& in, uint32_t heard, NetSnapshotOutline& outline);

/**
 * @brief Read what a snapshot says of one entity onto the one here: its components, and which of them are gone.
 *
 * @param scene     The world to write into.
 * @param entity    The entity here.
 * @param types     Which types to read, one bit for each of the schema.
 * @param packet    The packet that the snapshot came in.
 * @param described What outlineSnapshot() found of the entity in it.
 * @param resolve   Gives the entity here that a component names by the server's slot.
 */
void readDescribed(
    Scene& scene,
    EntityId entity,
    uint32_t types,
    const std::vector<uint8_t>& packet,
    const NetSnapshotOutline::Described& described,
    const EntityResolver& resolve
);

} // namespace Vkm::Engine
