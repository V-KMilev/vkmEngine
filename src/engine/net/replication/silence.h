#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct NetType;

/**
 * @brief Why an entity is not described on the wire, or None when it is.
 */
enum class NetSilence : uint8_t {
    None,              ///< It is on the wire.
    PosedByAnimation,  ///< Both ends work that out alike (isPosedByAnimation).
    StaticBody,        ///< It never could move (Rigidbody::couldMove), so both ends have it exactly as the scene file says. A quantized copy would be off.
    FixedMesh,         ///< It has a Mesh with Mesh::movable off and no Rigidbody, so it never moves.
    Local,             ///< Each end runs it for itself (runsAtEachEnd).
};

/**
 * @brief Whether each end runs an entity for itself, because it or one above it has a NetLocal or a Camera.
 * @brief Whether each end runs an entity for itself, because it or one above it has a NetLocal, a Camera, a CharacterEye or a UICanvas.
 *
 * @param scene  The world that holds the entity.
 * @param entity The entity asked about.
 * @return True when no end tells another about it.
 */
bool runsAtEachEnd(const Scene& scene, EntityId entity);

/**
 * @brief Make each end run what a prefab that all share has below its root (NetLocal), as only the root is told of.
 *
 * @param scene The world that holds the instance.
 * @param root  The root of what NetSession::instantiateShared built, at the server or at a client.
 */
void runPartsAtEachEnd(Scene& scene, EntityId root);

/**
 * @brief Whether each end moves an entity for itself, because the server never says where it is.
 *
 * It is netSilence() without PosedByAnimation: a bone that the animation places follows the pose at every end, and nothing else moves it.
 *
 * @param scene  The world that holds the entity.
 * @param entity The entity asked about.
 * @return True when no snapshot would ever move it.
 */
bool movesAtEachEnd(const Scene& scene, EntityId entity);

/**
 * @brief Find out why an entity is kept off the wire, if it is.
 *
 * @param scene  The world that holds the entity.
 * @param entity The entity asked about.
 * @return Why it is off the wire, or None.
 */
NetSilence netSilence(const Scene& scene, EntityId entity);

/**
 * @brief What netSilence() says of every entity in a world, worked out once for each round of snapshots.
 */
class NetSilenceMap {
    public:
        NetSilenceMap() = default;
        ~NetSilenceMap() = default;

        NetSilenceMap(const NetSilenceMap& other) = delete;
        NetSilenceMap& operator=(const NetSilenceMap& other) = delete;

        NetSilenceMap(NetSilenceMap && other) = delete;
        NetSilenceMap& operator=(NetSilenceMap && other) = delete;

    public:
        /**
         * @brief Work out the answer for every entity, in place of the last ones.
         *
         * @param scene The world as this round describes it.
         */
        void build(const Scene& scene);

        /**
         * @brief What netSilence() said of an entity at the last build().
         *
         * @param entity Alive in the world the map was built from, or null, which has None.
         * @return Why it is off the wire, or None.
         */
        NetSilence of(EntityId entity) const;

    private:
        std::vector<bool>       m_posed;   ///< The slots whose entities the animation poses. Used by build() alone.
        std::vector<NetSilence> m_bySlot;  ///< A slot past the end has None.
};

/// What an author is told about one reason an entity is off the wire.
struct NetSilenceText {
    const char* label       = nullptr;  ///< A few words, to follow "Off the wire: ".
    const char* explanation = nullptr;  ///< Why that keeps the entity off the wire, in full.
};

/**
 * @brief What to tell an author about a reason.
 *
 * @param reason Why the entity is not described.
 * @return The label and explanation; both null when the entity replicates.
 */
NetSilenceText explain(NetSilence reason);

/**
 * @brief Reports each replicated component of the game that sits on an entity kept off the wire, once.
 *
 * The server would write to it, and no client would ever be told.
 */
class NetSilenceWatch {
    public:
        NetSilenceWatch() = default;
        ~NetSilenceWatch() = default;

        NetSilenceWatch(const NetSilenceWatch& other) = delete;
        NetSilenceWatch& operator=(const NetSilenceWatch& other) = delete;

        NetSilenceWatch(NetSilenceWatch && other) = delete;
        NetSilenceWatch& operator=(NetSilenceWatch && other) = delete;

    public:
        /**
         * @brief Check the game's replicated components that were not checked before, and report those on an entity kept off the wire (reportError).
         *
         * @param scene The world as the frame left it. In another world than at the last call, everything is checked again.
         */
        void report(const Scene& scene);

    private:
        /// The entities with one replicated type that were checked.
        struct Judged {
            std::string           type;            ///< Another type can be at this index once a reload has rebuilt the schema.
            bool                  engine = false;  ///< One of the engine's own types, which are never checked.
            std::vector<EntityId> bySlot;          ///< Another entity in the same slot is checked again.
        };

    private:
        /// Check the entities with @p type that are not in @p judged yet, and report those kept off the wire.
        void judge(const Scene& scene, const NetType& type, Judged& judged);

    private:
        std::vector<Judged>   m_judged;     ///< One for each type, by its index on the wire.
        std::vector<EntityId> m_holders;    ///< The entities with the type being checked, kept for its capacity.
        uint64_t              m_world = 0;  ///< The Scene::epoch of the world that m_judged is about.
};

} // namespace Vkm::Engine
