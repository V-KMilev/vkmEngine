#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Numbers entities by their place in a list, from 1.
 *
 * An EntityNamer and an EntityResolver can both wrap it, so a load finds exactly what the save named, a destroyed entity too.
 */
class EntityPlaces {
    public:
        /**
         * @brief Begin with a list.
         *
         * @param entities Numbered in this order. A null one only takes up its place.
         */
        explicit EntityPlaces(std::vector<EntityId> entities = {}) : m_entities(std::move(entities)) {
            for (size_t i = 0; i < m_entities.size(); ++i) {
                if (m_entities[i]) m_places.emplace(keyOf(m_entities[i]), static_cast<uint32_t>(i + 1));
            }
        }
        ~EntityPlaces() = default;

        EntityPlaces(const EntityPlaces& other) = default;
        EntityPlaces& operator=(const EntityPlaces& other) = default;

        EntityPlaces(EntityPlaces && other) = default;
        EntityPlaces& operator=(EntityPlaces && other) = default;

    public:
        /// The place of @p entity, which goes to the end of the list when it is not in it.
        uint32_t operator()(EntityId entity) {
            const uint32_t held = find(entity);
            if (held) return held;
            m_entities.push_back(entity);
            return m_places[keyOf(entity)] = static_cast<uint32_t>(m_entities.size());
        }

        /// The entity at @p place, which is above 0, or null past the end of the list.
        EntityId operator()(uint32_t place) const {
            return place <= m_entities.size() ? m_entities[place - 1] : EntityId{};
        }

        /// The place of @p entity, or 0 when it is not in the list.
        uint32_t find(EntityId entity) const {
            const auto place = m_places.find(keyOf(entity));
            return place != m_places.end() ? place->second : 0;
        }

        const std::vector<EntityId>& entities() const { return m_entities; }

    private:
        static uint64_t keyOf(EntityId entity) {
            return (uint64_t(entity.generation()) << 32) | entity.slot();
        }

    private:
        std::vector<EntityId>                  m_entities;
        std::unordered_map<uint64_t, uint32_t> m_places;
};

} // namespace Vkm::Engine
