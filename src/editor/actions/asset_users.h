#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "resource/asset_type.h"
#include "world_stamp.h"

namespace Vkm::Engine {

struct EditorCoreContext;
class ResourceManager;
class Scene;

/**
 * @brief Who uses each loaded asset.
 *
 * During a gesture or a play session, the answer is from before it, unless another world has opened since.
 */
class AssetUsers {
    public:
        /// What uses the assets of one kind, by slot.
        struct Kind {
            std::vector<uint8_t>  used;      ///< Not zero where an entity, the sky or another asset uses the slot, or another read of its file.
            std::vector<uint32_t> entities;  ///< How many entities name the slot.

            bool isUsed(uint32_t slot) const { return slot < used.size() && used[slot] != 0; }

            uint32_t entitiesUsing(uint32_t slot) const {
                return slot < entities.size() ? entities[slot] : 0;
            }
        };

    public:
        AssetUsers() = default;
        ~AssetUsers() = default;

        AssetUsers(const AssetUsers& other) = delete;
        AssetUsers& operator=(const AssetUsers& other) = delete;

        AssetUsers(AssetUsers && other) = delete;
        AssetUsers& operator=(AssetUsers && other) = delete;

    public:
        /**
         * @brief What uses the assets of @p type.
         *
         * @param ec   The frame.
         * @param type The kind to look up.
         * @return Valid until the next call.
         */
        const Kind& of(const EditorCoreContext& ec, AssetType type);

    private:
        /// Count the entities that name each slot, and mark the slots that anything uses.
        void work(const Scene& scene, const ResourceManager& resources);

    private:
        std::optional<WorldStamp>                               m_made;       ///< The world that the last walk saw. None before the first call.
        uint64_t                                                m_graph = 0;  ///< The ResourceManager::epoch that the slots belong to.
        std::array<Kind, static_cast<size_t>(AssetType::Count)> m_kinds;      ///< Indexed by AssetType.
        std::vector<uint8_t>                                    m_marks;      ///< Kept to reuse its memory. All zero between uses.
        std::vector<uint32_t>                                   m_marked;     ///< The slots marked in m_marks.
};

} // namespace Vkm::Engine
