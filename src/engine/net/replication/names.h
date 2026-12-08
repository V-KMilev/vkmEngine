#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Says which entity of this end each of the server's slots names.
 *
 * In the world that both ends loaded, a slot means the same at both.
 *
 * An entity that the server made later is made here too, at the server's slot when that is free and at another one when an entity of this end's own is there.
 */
class NetNames {
    public:
        NetNames() = default;
        ~NetNames() = default;

        NetNames(const NetNames& other) = default;
        NetNames& operator=(const NetNames& other) = default;

        NetNames(NetNames && other) = default;
        NetNames& operator=(NetNames && other) = default;

    public:
        /**
         * @brief Take the world as it was loaded.
         *
         * Each of its entities is named by its own slot.
         *
         * @param scene The world, before anything in it has run.
         */
        void adoptWorld(const Scene& scene);

        /**
         * @brief Find the entity that a slot of the server's names here.
         *
         * @param scene The world it is in.
         * @param slot  The server's slot.
         * @return The entity, or a null id when this end does not have it.
         */
        EntityId find(const Scene& scene, uint32_t slot) const;

        /**
         * @brief Find the server's slot that names @p entity here.
         *
         * @param scene  The world it is in.
         * @param entity An entity of this end's.
         * @return The slot, or 0 when the entity is this end's own.
         */
        uint32_t slotOf(const Scene& scene, EntityId entity) const;

        /**
         * @brief Find the entity that a slot of the server's names here, and make it when this end does not have it yet.
         *
         * @param scene The world it is in, or is made in.
         * @param slot  The server's slot.
         * @return The entity, or a null id for a slot that the wire may not name.
         */
        EntityId claim(Scene& scene, uint32_t slot);

        /**
         * @brief Destroy the entity that a slot of the server's names here, with its subtree.
         *
         * @param scene The world it is in.
         * @param slot  The server's slot.
         */
        void forget(Scene& scene, uint32_t slot);

        /**
         * @brief Forget the entities this session made.
         *
         * The world as it was loaded is kept for the next session, and sweepEnded() destroys the entities.
         */
        void endSession();

        /**
         * @brief Destroy the entities that the last ended session made, with their subtrees.
         *
         * When the world was replaced since, they are gone already.
         *
         * @param scene The world as it is now.
         */
        void sweepEnded(Scene& scene);

        /// Forget everything, the loaded world too, as it was replaced.
        void clear();

    private:
        std::vector<EntityId>                  m_world;      ///< As it was loaded, by slot. Null where there was none, and where one was forgotten.
        std::unordered_map<uint32_t, EntityId> m_claimed;    ///< The entities made here for those the server made later, by the server's slot.
        std::unordered_map<uint32_t, uint32_t> m_server;     ///< The server's slot of each entity that claim() made, by its slot here. Any other entity has the same slot at both ends.
        std::vector<EntityId>                  m_ended;      ///< The entities the last session made, for sweepEnded() to destroy.
        uint64_t                               m_epoch = 0;  ///< The Scene::epoch of the world that all these entities are in.
        bool                                   m_crowded = false;  ///< Whether this session logged that an entity had to be made at another slot.
};

} // namespace Vkm::Engine
