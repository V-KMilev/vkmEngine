#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "ecs/entity.h"
#include "system/render/data/decal_data.h"

namespace Vkm::Engine {

class HiddenSet;
class Scene;
struct Decal;

/**
 * @brief The engine's list of a scene's decals, kept between frames: an entry a Decal, its record redone only when what it was made from changes.
 *
 * A backend keeps its own copy on the GPU, which takes from set() what changed (DecalSet).
 *
 * Each update compares every Decal's world matrix, fields and hidden state with its entry's, so a decal that lies still costs that compare. The records keep the order their Decals were added in: a new one goes last, and a removed one leaves a gap that lands on nothing until the table packs. Another scene, or a new world in it (Scene::epoch), starts the table empty under a new source.
 */
class DecalTable {
    public:
        DecalTable();
        ~DecalTable();

        DecalTable(const DecalTable& other) = delete;
        DecalTable& operator=(const DecalTable& other) = delete;

        DecalTable(DecalTable && other) = delete;
        DecalTable& operator=(DecalTable && other) = delete;

    public:
        /**
         * @brief Brings the entries up to @p scene's Decals.
         *
         * @param scene  The scene whose Decals it holds.
         * @param hidden What the view hides, as gaps; null hides nothing.
         */
        void update(const Scene& scene, const HiddenSet* hidden);

        /// The records as a reader takes them, valid until the next update().
        DecalSet set() const;

        /// A source no table or other owner of a DecalSet has had.
        static uint64_t newSource();

    private:
        /**
         * @brief What an entry's record is made from: the world matrix and the Decal's fields.
         *
         * landsOn 0 for a gap: hidden, or without a material or a Transform.
         */
        struct Made {
            glm::mat4      world{1.0f};
            glm::vec4      tint{1.0f};
            float          angleFade = 0.0f;
            MaterialHandle material;
            uint32_t       landsOn   = 0;

            bool operator==(const Made& other) const;
        };

        struct Entry {
            EntityId   id;    ///< With its generation; none once the entity or its Decal is gone.
            Made       made;
            Math::AABB box;   ///< The record's box in the world.
        };

        /// What compare() put in m_changed and m_fresh.
        struct Found {
            uint32_t changed = 0;
            uint32_t fresh   = 0;
        };

        /// What @p decal of entity @p id makes now.
        static Made madeOf(const Scene& scene, const HiddenSet* hidden, EntityId id, const Decal& decal);

        /// Compares every Decal with its entry, shared with the pool once that pays.
        Found compare(const Scene& scene, const HiddenSet* hidden);

        void restart(const Scene& scene);
        void redo(uint32_t place, const Made& made);
        void vacateGone(const Scene& scene);
        void appendFresh(const Scene& scene, const HiddenSet* hidden, uint32_t fresh);
        void pack();
        void measure();
        void touch(uint32_t place);
        uint32_t acquire(MaterialHandle material);
        void release(uint32_t at);

    private:
        const Scene* m_scene  = nullptr;
        uint64_t     m_epoch  = 0;
        uint64_t     m_source = 0;

        std::vector<Entry>     m_entries;
        std::vector<DecalData> m_records;     ///< By entry.
        std::vector<uint32_t>  m_placeOf;     ///< By entity slot: its entry's place, plus one; 0 for none.
        uint32_t               m_found  = 0;  ///< Entries with an entity.
        uint32_t               m_laying = 0;  ///< Records that land on something.

        std::vector<MaterialHandle> m_materials;      ///< By place; null where no record uses one.
        std::vector<uint32_t>       m_uses;           ///< By place: the records using it.
        std::vector<uint32_t>       m_materialAt;     ///< By handle id: its place, plus one; 0 for none.
        std::vector<uint32_t>       m_freeMaterials;  ///< Places no record uses.

        Math::AABB m_bounds     = Math::AABB::empty();
        float      m_size       = 0.0f;
        uint32_t   m_measuredAt = 0;  ///< m_laying when the bounds and the median were last measured.

        uint64_t m_version      = 0;
        uint32_t m_changedFirst = 0;  ///< The range of the last update that changed the records: what a reader one version behind takes.
        uint32_t m_changedEnd   = 0;
        uint32_t m_touchFirst   = 0;  ///< The range this update changed so far, empty while first is past end.
        uint32_t m_touchEnd     = 0;
        bool     m_past         = false;  ///< Said in the log that the oldest are no longer drawn.

        std::vector<uint32_t> m_changed;  ///< Scratch, as long as the Decals: the entries an update found changed.
        std::vector<uint32_t> m_fresh;    ///< Scratch, as long as the Decals: those, by storage place, an update found no entry for.
        std::vector<float>    m_widest;   ///< Scratch for measure().
};

} // namespace Vkm::Engine
