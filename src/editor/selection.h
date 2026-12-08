#pragma once

#include <algorithm>
#include <vector>

#include "ecs/entity.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

/// The keys held during a click.
struct Modifiers {
    bool ctrl  = false;
    bool shift = false;
};

/**
 * @brief What is selected: either entities, with one of them active, or the World.
 */
class Selection {
    public:
        Selection() = default;
        ~Selection() = default;

        Selection(const Selection& other) = default;
        Selection& operator=(const Selection& other) = default;

        Selection(Selection && other) = default;
        Selection& operator=(Selection && other) = default;

    public:
        /**
         * @brief Select only @p id.
         *
         * @param id The entity to select.
         */
        void select(EntityId id) {
            clear();
            add(id);
        }

        /**
         * @brief Add @p id to the selection and make it the active entity.
         *
         * @param id One that is already selected only becomes active.
         */
        void add(EntityId id) {
            if (!contains(id)) {
                m_entities.push_back(id);
                if (id.slot() >= m_bySlot.size()) m_bySlot.resize(id.slot() + 1);
                m_bySlot[id.slot()] = id;
            }
            m_active = id;
            m_world  = false;
        }

        /**
         * @brief Apply a click on @p id.
         *
         * A plain click selects it alone, Ctrl toggles it, and Shift adds it.
         *
         * @param id   Null for empty space, which clears the selection unless a key is held.
         * @param keys The keys held.
         */
        void click(EntityId id, Modifiers keys) {
            if (!id) {
                if (!keys.ctrl && !keys.shift) clear();
            } else if (keys.ctrl) {
                toggle(id);
            } else if (keys.shift) {
                add(id);
            } else {
                select(id);
            }
        }

        /// Select the World, and no entity.
        void selectWorld() {
            clear();
            m_world = true;
        }

        /// Select nothing.
        void clear() {
            for (const EntityId id : m_entities) m_bySlot[id.slot()] = {};
            m_entities.clear();
            m_active = {};
            m_world  = false;
        }

        /**
         * @brief Make a selected entity the active one.
         *
         * @param id Any that is not selected is ignored.
         */
        void makeActive(EntityId id) {
            if (contains(id)) m_active = id;
        }

        /**
         * @brief Drop every selected entity that the scene no longer holds.
         *
         * @param scene The scene that the entities are in.
         */
        void prune(const Scene& scene) {
            std::vector<EntityId> dead;
            for (const EntityId id : m_entities) {
                if (!scene.isAlive(id)) dead.push_back(id);
            }
            for (const EntityId id : dead) drop(id);
        }

        /// Whether @p id is selected.
        bool contains(EntityId id) const {
            return id && id.slot() < m_bySlot.size() && m_bySlot[id.slot()] == id;
        }

        /// The active entity, or null when none is selected.
        EntityId active() const { return m_active; }

        /// Every selected entity, in the order they were picked.
        const std::vector<EntityId>& entities() const { return m_entities; }

        /// Whether the World is selected.
        bool world() const { return m_world; }

    private:
        /**
         * @brief Take @p id out of the selection if it is there, else add it.
         *
         * @param id The entity.
         */
        void toggle(EntityId id) {
            if (!contains(id)) {
                add(id);
                return;
            }
            drop(id);
            m_world = false;
        }

        /**
         * @brief Take out @p id, which must be selected.
         *
         * When it was active, the last one left becomes active.
         */
        void drop(EntityId id) {
            m_entities.erase(std::find(m_entities.begin(), m_entities.end(), id));
            m_bySlot[id.slot()] = {};
            if (m_active == id) m_active = m_entities.empty() ? EntityId{} : m_entities.back();
        }

    private:
        std::vector<EntityId> m_entities;
        std::vector<EntityId> m_bySlot;  ///< The selected id at each slot. It is a whole id, so an entity that reuses a slot does not count as selected.
        EntityId              m_active;  ///< One of m_entities, or null when that is empty.
        bool                  m_world = false;
};

} // namespace Vkm::Engine
