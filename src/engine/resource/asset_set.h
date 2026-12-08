#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_set>

#include "base/container/storage_index.h"
#include "resource/asset_type.h"
#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief A set of assets, each given by its kind and its handle's key.
 */
class AssetSet {
    public:
        AssetSet() = default;
        ~AssetSet() = default;

        AssetSet(const AssetSet& other) = default;
        AssetSet& operator=(const AssetSet& other) = default;

        AssetSet(AssetSet && other) = default;
        AssetSet& operator=(AssetSet && other) = default;

    public:
        /**
         * @brief Put @p key of @p type in the set.
         *
         * @return Whether it was not in the set before.
         */
        bool add(AssetType type, StorageIndex key) {
            return m_kinds[static_cast<size_t>(type)].insert(packed(key)).second;
        }

        /// Put the asset @p handle names in the set (see the other add()).
        template<typename T>
        bool add(const Handle<T>& handle) { return add(ASSET_TYPE<T>, handle.key); }

        /// Whether @p key of @p type is in the set.
        bool has(AssetType type, StorageIndex key) const {
            return m_kinds[static_cast<size_t>(type)].count(packed(key)) > 0;
        }

        /// Whether the asset @p handle names is in the set.
        template<typename T>
        bool has(const Handle<T>& handle) const { return has(ASSET_TYPE<T>, handle.key); }

        /**
         * @brief Call @p fn with each asset in the set, one kind after another.
         *
         * Within a kind the order is not defined.
         *
         * @tparam Fn Callable taking (AssetType, StorageIndex).
         */
        template<typename Fn>
        void forEach(Fn&& fn) const {
            for (size_t kind = 0; kind < m_kinds.size(); ++kind) {
                for (const uint64_t key : m_kinds[kind]) fn(static_cast<AssetType>(kind), unpacked(key));
            }
        }

        /// How many assets are in the set.
        size_t size() const {
            size_t count = 0;
            for (const auto& kind : m_kinds) count += kind.size();
            return count;
        }

        /// Empty the set.
        void clear() {
            for (auto& kind : m_kinds) kind.clear();
        }

    private:
        static uint64_t packed(StorageIndex key) { return (uint64_t{key.index} << 32) | key.generation; }

        static StorageIndex unpacked(uint64_t key) {
            return StorageIndex{static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key)};
        }

    private:
        std::array<std::unordered_set<uint64_t>, static_cast<size_t>(AssetType::Count)> m_kinds;  ///< The keys of each kind, as packed() makes them.
};

} // namespace Vkm::Engine
