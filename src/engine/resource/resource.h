#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief The cells [i0, i1] by [j0, j1] of an asset's grid, both ends included, where i is the column and j the row.
 *
 * For a texture a cell is a texel of its first level, and for a terrain a grid vertex.
 */
struct GridRegion {
    int i0 = 0;
    int j0 = 0;
    int i1 = -1;  ///< Below i0 when the region holds no cell.
    int j1 = -1;

    bool empty() const { return i1 < i0 || j1 < j0; }

    int64_t cells() const { return empty() ? 0 : (int64_t{i1} - i0 + 1) * (int64_t{j1} - j0 + 1); }

    /// Grow the region until it holds @p other too.
    void add(const GridRegion& other) {
        if (other.empty()) return;
        if (empty()) {
            *this = other;
            return;
        }
        i0 = std::min(i0, other.i0);
        j0 = std::min(j0, other.j0);
        i1 = std::max(i1, other.i1);
        j1 = std::max(j1, other.j1);
    }
};

/**
 * @brief Add a region to a list of regions that are each read on their own.
 *
 * Two become one when the box around both holds no more cells than the two do together.
 *
 * @param apart  The regions so far, none of them empty.
 * @param region The region to add. An empty one adds nothing.
 */
void addApart(std::vector<GridRegion>& apart, GridRegion region);

/**
 * @brief Base class of every asset type, with the asset's identity: its name, its uid and its version.
 *
 * Only the manager writes them (ResourceManager::add, rename).
 */
class Resource {
    public:
        static constexpr size_t KEPT_CHANGES = 121;  ///< How many commits back changedSince() can answer for: one for each tick of the longest frame at the highest tick rate, and one for the frame's update, which clock.cpp asserts.

    public:
        Resource() = default;
        ~Resource() = default;

        /**
         * @brief Copy the contents and the name.
         *
         * The copy gets its own uid and version when it is added, and does not count as read from any file.
         *
         * @param other The asset to copy.
         */
        Resource(const Resource& other);
        /**
         * @brief It would drop the uid and version.
         *
         * To replace an asset's contents, use ResourceManager::add() under the same name, or swapValue().
         */
        Resource& operator=(const Resource& other) = delete;

        Resource(Resource && other) noexcept = default;
        Resource& operator=(Resource && other) noexcept = default;

    public:
        /**
         * @brief The name that files store (docs/io/using.md, "Names").
         *
         * Once added, it is not empty and no other asset of its kind has it, except a texture read for another use (TextureUse).
         */
        const std::string& name() const noexcept { return m_name; }

        /**
         * @brief An id that no other asset of this process has, given by add().
         *
         * It names the asset, not the slot the asset is in.
         */
        uint64_t uid() const noexcept { return m_uid; }

        /// A counter that moves with every commit, swap or replace.
        uint64_t version() const noexcept { return m_version; }

        /// Whether it was added with ResourceManager::addPrivate, so that it is not shown to the user and not saved.
        bool isHidden() const noexcept { return m_hidden; }

        /**
         * @brief Whether the asset still holds what the last read of its file gave it, with no commit, swap or replace since (ResourceManager::markRead).
         *
         * False for an asset made in code.
         */
        bool isAsRead() const noexcept { return m_readVersion == m_version; }

        /**
         * @brief The key of the cooked file it was last read from or saved as (TableRow::cooked), also when it has changed since.
         *
         * 0 for an asset made in code and never saved.
         */
        uint64_t cooked() const noexcept { return m_cooked; }

        /// For the code that reads the asset or writes its file.
        void setCooked(uint64_t key) noexcept { m_cooked = key; }

        /**
         * @brief Where the asset's grid has changed since a version, if every change since then said where (ResourceManager::commit with regions).
         *
         * @param since A version of this asset that the caller has read.
         * @return The regions, kept apart (addApart); an empty list when nothing changed. No value when a change did not say where it was, or when @p since is more than KEPT_CHANGES commits back.
         */
        std::optional<std::vector<GridRegion>> changedSince(uint64_t since) const;

    private:
        friend class ResourceManager;

    private:
        /// Move the version on, for a change that does not say where it is.
        void change();

        /// Move the version on, for a change that lies in @p regions.
        void change(std::vector<GridRegion> regions);

    private:
        uint64_t                             m_version     = 1;
        uint64_t                             m_readVersion = 0;  ///< The version right after its file was last read; 0 for an asset never read.
        uint64_t                             m_cooked      = 0;
        uint64_t                             m_uid         = 0;
        std::string                          m_name;
        bool                                 m_hidden      = false;
        std::vector<std::vector<GridRegion>> m_changes;          ///< Where each of the last KEPT_CHANGES changes was, the newest last. A change that does not say where it was empties the list.
};

} // namespace Vkm::Engine
