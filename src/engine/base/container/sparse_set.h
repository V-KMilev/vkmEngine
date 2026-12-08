#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <vector>

#include "vkm_log/assert.h"

namespace Vkm::Engine {

/**
 * @brief A SparseSet without its element type.
 */
class ISparseSet {
    public:
        ISparseSet() = default;
        virtual ~ISparseSet() = default;

        ISparseSet(const ISparseSet& other) = delete;
        ISparseSet& operator=(const ISparseSet& other) = delete;

        ISparseSet(ISparseSet && other) = delete;
        ISparseSet& operator=(ISparseSet && other) = delete;

        /**
         * @brief Remove the element under a key, if there is one.
         *
         * @param key The element's key.
         */
        virtual void removeIfPresent(uint32_t key) = 0;

        /**
         * @brief Free the unused memory of the sparse array.
         *
         * The elements stay.
         */
        virtual void compact() = 0;

        /**
         * @brief A copy of the set, with every element under the same key.
         *
         * It makes every component type need a copy constructor.
         *
         * @return The copy.
         */
        virtual std::unique_ptr<ISparseSet> clone() const = 0;

        /**
         * @brief Copy some elements into another set, each under a new key.
         *
         * @param into Must hold none of the keys in @p to. When null, a set is made once there is an element to copy.
         * @param from The keys to copy. One that this set does not hold is skipped.
         * @param to   The new keys, one for each of @p from.
         */
        virtual void copyTo(
            std::unique_ptr<ISparseSet>& into,
            const std::vector<uint32_t>& from,
            const std::vector<uint32_t>& to
        ) const = 0;

        /// The bytes of the object and its arrays, without what an element owns elsewhere.
        virtual size_t bytes() const = 0;
};

/**
 * @brief Elements packed without gaps in one array, each found by a key that the caller chooses.
 *
 * Removing one moves the last element into its place.
 *
 * @tparam T The element type.
 */
template<typename T>
class SparseSet : public ISparseSet {
    public:
        SparseSet() = default;
        ~SparseSet() override = default;

        SparseSet(const SparseSet& other) = delete;
        SparseSet& operator=(const SparseSet& other) = delete;

        SparseSet(SparseSet && other) = delete;
        SparseSet& operator=(SparseSet && other) = delete;

    public:
        /**
         * @brief Add an element.
         *
         * @param key   Not 0, and not in use.
         * @param value The element.
         * @return The stored element.
         */
        T& add(uint32_t key, T && value)     { return addInternal(key, std::move(value)); }
        T& add(uint32_t key, const T& value) { return addInternal(key, value); }

        /**
         * @brief Remove the element under a key.
         *
         * @param key Must hold an element.
         */
        void remove(uint32_t key) {
            if (!VKM_GUARD(contains(key), "SparseSet::remove: key %u holds nothing", key)) return;

            uint32_t dataIdx = m_dataIndex[key];
            uint32_t lastIdx = static_cast<uint32_t>(m_data.size() - 1);

            if (dataIdx != lastIdx) {
                m_data[dataIdx] = std::move(m_data[lastIdx]);

                m_dataId[dataIdx]              = m_dataId[lastIdx];
                m_stamps[dataIdx]              = m_stamps[lastIdx];
                m_dataIndex[m_dataId[dataIdx]] = dataIdx;
            }

            m_data.pop_back();
            m_dataId.pop_back();
            m_stamps.pop_back();
            m_dataIndex[key] = EMPTY;
            ++m_structure;
        }

        /**
         * @brief Remove the element under a key, if there is one.
         *
         * @param key Any value.
         */
        void removeIfPresent(uint32_t key) override {
            if (contains(key)) remove(key);
        }

        /**
         * @brief Whether a key holds an element.
         *
         * @param key Any value.
         * @return True when an element is stored under the key.
         */
        bool contains(uint32_t key) const {
            return key < m_dataIndex.size() && m_dataIndex[key] != EMPTY;
        }

        /**
         * @brief The element under a key.
         *
         * @param key Must hold an element.
         * @return The stored element.
         */
        T& get(uint32_t key) {
            VKM_ASSERT(contains(key), "SparseSet::get called with invalid key");
            return m_data[m_dataIndex[key]];
        }

        const T& get(uint32_t key) const {
            VKM_ASSERT(contains(key), "SparseSet::get called with invalid key");
            return m_data[m_dataIndex[key]];
        }

    public:
        /**
         * @brief Call @p fn for every element, in the order they are stored.
         *
         * @tparam Fn Takes uint32_t and T&.
         * @param fn Callable as void(uint32_t key, T&). It must not add or remove elements.
         */
        template<typename Fn>
        void forEach(Fn&& fn) {
            for (uint32_t i = 0; i < m_data.size(); ++i) {
                fn(m_dataId[i], m_data[i]);
            }
        }

        template<typename Fn>
        void forEach(Fn&& fn) const {
            for (uint32_t i = 0; i < m_data.size(); ++i) {
                fn(m_dataId[i], m_data[i]);
            }
        }

        /**
         * @brief How many elements the set holds.
         *
         * @return The count.
         */
        size_t size() const { return m_data.size(); }

        /**
         * @brief Remove every element, and keep the memory.
         */
        void clear() {
            m_data.clear();
            m_dataId.clear();
            m_stamps.clear();
            std::fill(m_dataIndex.begin(), m_dataIndex.end(), EMPTY);
            ++m_structure;
        }

        /**
         * @brief Shrink the sparse array to what its highest key needs.
         */
        void compact() override {
            if (m_data.empty()) {
                m_dataIndex.clear();
            } else {
                uint32_t maxKey = 0;
                for (uint32_t i = 0; i < m_dataId.size(); ++i) {
                    if (m_dataId[i] > maxKey) maxKey = m_dataId[i];
                }
                if (maxKey + 1 < m_dataIndex.size()) m_dataIndex.resize(maxKey + 1);
            }
            m_dataIndex.shrink_to_fit();
        }

        std::unique_ptr<ISparseSet> clone() const override {
            return std::unique_ptr<ISparseSet>(new SparseSet(*this, Cloning{}));
        }

        void copyTo(
            std::unique_ptr<ISparseSet>& into,
            const std::vector<uint32_t>& from,
            const std::vector<uint32_t>& to
        ) const override {
            for (size_t i = 0; i < from.size(); ++i) {
                if (!contains(from[i])) continue;
                if (!into) into = std::make_unique<SparseSet>();
                static_cast<SparseSet&>(*into).add(to[i], get(from[i]));
            }
        }

        size_t bytes() const override {
            const size_t keys = (m_dataIndex.capacity() + m_dataId.capacity()) * sizeof(uint32_t);
            return sizeof(*this) + keys + m_data.capacity() * sizeof(T)
                + m_stamps.capacity() * sizeof(uint64_t);
        }

        /**
         * @brief The key of the element at a place in the packed array.
         *
         * @param denseIndex The place, below size().
         * @return The key of the element there.
         */
        uint32_t keyAt(uint32_t denseIndex) const { return m_dataId[denseIndex]; }

        /**
         * @brief The place of an element in the packed array.
         *
         * This is the inverse of keyAt().
         *
         * @param key Must hold an element.
         * @return The place, below size().
         */
        uint32_t indexOf(uint32_t key) const {
            VKM_ASSERT(contains(key), "SparseSet::indexOf called with invalid key");
            return m_dataIndex[key];
        }

        /**
         * @brief A number that changes with every add, remove and clear, but not with the value of an element.
         *
         * @return How many there were so far.
         */
        uint64_t structure() const { return m_structure; }

        /**
         * @brief A number that names the add that stored the element at a place.
         *
         * While it is the same, the place holds the same element.
         *
         * @param denseIndex The place, below size().
         * @return The element's stamp.
         */
        uint64_t stampAt(uint32_t denseIndex) const { return m_stamps[denseIndex]; }

        /**
         * @brief The element at a place in the packed array.
         *
         * @param denseIndex The place, below size().
         * @return The element there.
         */
        T&       dataAt(uint32_t denseIndex)       { return m_data[denseIndex]; }
        const T& dataAt(uint32_t denseIndex) const { return m_data[denseIndex]; }

    private:
        static constexpr uint32_t EMPTY = UINT32_MAX;

        /// Selects the constructor that only clone() calls.
        struct Cloning {};

        /// Copy every element under its key.
        SparseSet(const SparseSet& other, Cloning)
            : m_dataIndex(other.m_dataIndex)
            , m_dataId(other.m_dataId)
            , m_data(other.m_data)
            , m_stamps(other.m_stamps)
            , m_structure(other.m_structure)
        {}

        /**
         * @brief Grow the sparse array, if needed, so that a key is a valid index into it.
         *
         * @param key The key.
         */
        void ensureCapacity(uint32_t key) {
            if (key >= m_dataIndex.size())
                m_dataIndex.resize(key + 1, EMPTY);
        }

        /**
         * @brief Construct an element at the end of the packed array, and record where it is.
         *
         * @tparam Args What a constructor of T takes.
         * @param key  Not 0, and not in use.
         * @param args Passed on to T's constructor.
         * @return The new element.
         */
        template<typename... Args>
        T& addInternal(uint32_t key, Args&&... args) {
            VKM_ASSERT(key != EMPTY, "SparseSet::add key cannot be EMPTY sentinel");
            VKM_ASSERT(key != 0, "SparseSet::add key 0 is reserved");
            ensureCapacity(key);
            const bool unclaimed = VKM_GUARD(!contains(key), "SparseSet::add: key %u is taken", key);
            if (!unclaimed) return m_data[m_dataIndex[key]];

            uint32_t dataIdx = static_cast<uint32_t>(m_data.size());

            m_data.emplace_back(std::forward<Args>(args)...);
            m_dataId.push_back(key);
            m_dataIndex[key] = dataIdx;
            m_stamps.push_back(++m_structure);

            return m_data[dataIdx];
        }

    private:
        std::vector<uint32_t> m_dataIndex;      ///< By key: the place of its element in the packed arrays, or EMPTY.
        std::vector<uint32_t> m_dataId;         ///< By place: the key of its element.
        std::vector<T>        m_data;
        std::vector<uint64_t> m_stamps;         ///< By place. See stampAt().
        uint64_t              m_structure = 0;  ///< See structure().
};

} // namespace Vkm::Engine
