#pragma once

#include <cstdint>
#include <vector>

#include "ecs/scene.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_set.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

/**
 * @brief The world from before Play, kept in memory with the same entity ids until Stop puts it back.
 */
class PlaySnapshot {
    public:
        PlaySnapshot() = default;
        ~PlaySnapshot() = default;

        PlaySnapshot(const PlaySnapshot& other) = delete;
        PlaySnapshot& operator=(const PlaySnapshot& other) = delete;

        PlaySnapshot(PlaySnapshot && other) = delete;
        PlaySnapshot& operator=(PlaySnapshot && other) = delete;

    public:
        /// Whether a world is kept.
        bool hasWorld() const { return m_hasWorld; }

        /**
         * @brief Copy @p scene, the values of its materials and terrains, and the list of its assets.
         *
         * @param scene     The world to copy.
         * @param resources The world's assets.
         */
        void capture(const Scene& scene, const ResourceManager& resources);

        /// The world's assets at capture().
        const AssetSet& assets() const { return m_assets; }

        /**
         * @brief Put the kept world back into @p scene, and its assets into @p resources as they were at capture().
         *
         * Handles from before Play stay valid. hasWorld() stays true until release().
         *
         * @param scene     The session's world, which is replaced.
         * @param resources The session's assets. Those added during play are removed, except hidden ones and fonts.
         */
        void restoreInto(Scene& scene, ResourceManager& resources);

        /// Let go of the kept world.
        void release();

        /**
         * @brief The Scene::epoch() of the world at capture().
         *
         * @return The epoch. The running world has another one once the game has loaded a scene.
         */
        uint64_t epochAtCapture() const { return m_epoch; }

    private:
        /// An asset's value at capture(), with what a copy of the asset does not carry.
        template <typename T>
        struct Kept {
            Handle<T> handle;
            uint64_t  version = 0;
            uint64_t  cooked  = 0;
            bool      asRead  = false;  ///< Resource::isAsRead.
            T         value;
        };

    private:
        Scene                            m_world;             ///< The authored world.
        std::vector<Kept<MaterialAsset>> m_materials;
        std::vector<Kept<TerrainAsset>>  m_terrains;
        AssetSet                         m_assets;
        uint64_t                         m_epoch    = 0;
        bool                             m_hasWorld = false;
};

} // namespace Vkm::Engine
