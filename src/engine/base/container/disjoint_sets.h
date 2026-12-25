#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief Tells which indices of [0, count) have been joined, directly or through others.
 */
class DisjointSets {
    public:
        DisjointSets() = default;
        ~DisjointSets() = default;

        DisjointSets(const DisjointSets& other) = default;
        DisjointSets& operator=(const DisjointSets& other) = default;

        DisjointSets(DisjointSets && other) = default;
        DisjointSets& operator=(DisjointSets && other) = default;

    public:
        /// Start over with @p count indices, each alone in its own set.
        void reset(size_t count) {
            m_parent.resize(count);
            m_size.assign(count, 1);
            for (size_t i = 0; i < count; ++i) m_parent[i] = static_cast<uint32_t>(i);
        }

        /**
         * @brief The index that names the set holding @p i.
         *
         * Two indices of one set give the same name.
         */
        uint32_t find(uint32_t i) {
            while (m_parent[i] != i) {
                m_parent[i] = m_parent[m_parent[i]];
                i           = m_parent[i];
            }
            return i;
        }

        /// Join the set holding @p a and the set holding @p b into one.
        void join(uint32_t a, uint32_t b) {
            a = find(a);
            b = find(b);
            if (a == b) return;
            if (m_size[a] < m_size[b]) std::swap(a, b);
            m_parent[b] = a;
            m_size[a]  += m_size[b];
        }

    private:
        std::vector<uint32_t> m_parent;  ///< The index that names a set is its own parent.
        std::vector<uint32_t> m_size;    ///< Right only at the index that names a set.
};

} // namespace Vkm::Engine
