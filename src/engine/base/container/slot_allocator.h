#pragma once

#include <cstdint>
#include <vector>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "base/container/storage_index.h"

namespace Vkm::Engine {

/**
 * @brief Hands out numbered slots as handles.
 *
 * A slot issues each generation once, so a stale handle never names a newer owner. A freed handle can be brought back while no other has its slot, and a shelved one always.
 */
class SlotAllocator {
    public:
        static constexpr uint32_t MAX_CLAIMED_INDEX = 1u << 22;  ///< The highest index that allocateAt() claims. The index may come from a file or a datagram, and the table grows to reach it.
        static constexpr uint32_t CLAIMED_INDEX_BITS = [] {
            uint32_t bits = 0;
            for (uint32_t index = MAX_CLAIMED_INDEX; index != 0; index >>= 1) ++bits;
            return bits;
        }();  ///< The bits that hold MAX_CLAIMED_INDEX.

    public:
        SlotAllocator() : m_slots({SlotState{}}) {}
        ~SlotAllocator() = default;

        SlotAllocator(const SlotAllocator& other) = default;
        SlotAllocator& operator=(const SlotAllocator& other) = default;

        SlotAllocator(SlotAllocator && other) = default;
        SlotAllocator& operator=(SlotAllocator && other) = default;

    public:
        /**
         * @brief Issue a handle for a free slot.
         *
         * @param[out] recycled False when the slot is new, so nothing can be stored under its index yet.
         * @return The handle. Its index is above 0.
         */
        StorageIndex allocate(bool* recycled = nullptr) {
            bool reused = false;
            const uint32_t idx = allocateSlot(reused);
            if (recycled) *recycled = reused;
            ++m_liveCount;
            return StorageIndex{idx, m_slots[idx].issue()};
        }

        /**
         * @brief Free a handle, so that its slot can be issued again.
         *
         * @param id A live handle. Any other asserts and changes nothing.
         */
        void free(StorageIndex id) {
            if (release(id)) m_freeList.push_back(id.index);
        }

        /**
         * @brief Free a handle, and keep its slot for revive().
         *
         * allocate() does not issue the slot again before clear().
         *
         * @param id A live handle. Any other asserts and changes nothing.
         */
        void shelve(StorageIndex id) {
            if (release(id)) m_slots[id.index].shelve();
        }

        /**
         * @brief Whether a handle is still live.
         *
         * @param id The handle to test.
         * @return True when the slot is live and its generation is the handle's.
         */
        bool has(StorageIndex id) const {
            return id
                && id.index < m_slots.size()
                && m_slots[id.index].alive()
                && m_slots[id.index].generation() == id.generation;
        }

        /**
         * @brief The handle that a slot holds, or last held.
         *
         * @param index Any value.
         * @return The handle, or null when the index is past the table.
         */
        StorageIndex handleAt(uint32_t index) const {
            if (index >= m_slots.size()) return {};
            return StorageIndex{index, m_slots[index].generation()};
        }

        /**
         * @brief Whether the slot at @p index is live.
         *
         * @param index Any value.
         * @return True when that slot is live.
         */
        bool isAliveAtIndex(uint32_t index) const {
            return index > 0
                && index < m_slots.size()
                && m_slots[index].alive();
        }

        /**
         * @brief Issue a handle for the slot at a given index.
         *
         * @param index The slot to claim.
         * @return The handle, or null for slot 0, past MAX_CLAIMED_INDEX, or for a live slot, which also asserts.
         */
        StorageIndex allocateAt(uint32_t index) {
            if (index == 0 || index > MAX_CLAIMED_INDEX) return {};

            // The highest goes first, because allocate() takes from the back.
            const uint32_t oldSize = static_cast<uint32_t>(m_slots.size());
            while (m_slots.size() <= index) m_slots.push_back({});
            for (uint32_t gap = index; gap-- > oldSize;) m_freeList.push_back(gap);

            const bool unclaimed = VKM_GUARD(
                !m_slots[index].alive(),
                "SlotAllocator::allocateAt: slot %u is live",
                index
            );
            if (!unclaimed) return {};

            ++m_liveCount;
            return StorageIndex{index, m_slots[index].issue()};
        }

        /**
         * @brief Make a freed handle live again, in its own slot and with its own generation.
         *
         * @param id A handle that was freed. One never issued asserts.
         * @return @p id, or null when the slot is live or @p id was never issued.
         */
        StorageIndex revive(StorageIndex id) {
            const bool issued = id && id.index < m_slots.size() && m_slots[id.index].issued(id.generation);
            VKM_ASSERT(
                issued,
                "SlotAllocator::revive: slot %u never issued generation %u",
                id.index,
                id.generation
            );
            // Issued later, such an id would have two owners.
            if (!issued) {
                LOG_ERROR_C(
                    "CONTAINER",
                    "SlotAllocator::revive: slot %u never issued generation %u; nothing revived",
                    id.index,
                    id.generation
                );
                return {};
            }
            if (m_slots[id.index].alive()) return {};

            m_slots[id.index].occupy(id.generation);
            ++m_liveCount;
            return id;
        }

        /**
         * @brief Call @p fn for every live slot, from the lowest index to the highest.
         *
         * @tparam Fn Takes a uint32_t.
         * @param fn Callable as void(uint32_t index).
         */
        template<typename Fn>
        void forEach(Fn&& fn) const {
            for (uint32_t i = 1; i < m_slots.size(); ++i) {
                if (m_slots[i].alive()) fn(i);
            }
        }

        /**
         * @brief Free every slot.
         *
         * The floor of reserveBelow() stays.
         */
        void clear() {
            m_freeList.clear();
            m_reserved.clear();
            m_freeList.reserve(m_slots.size());
            // The highest goes first, because allocate() takes from the back.
            for (uint32_t i = static_cast<uint32_t>(m_slots.size()); i-- > 1;) {
                m_slots[i].release();
                m_freeList.push_back(i);
            }
            m_liveCount = 0;
        }

        /**
         * @brief Keep the slots below a floor out of allocate(), so that only allocateAt() claims them.
         *
         * @param floor The lowest slot that allocate() may return. Zero lifts the floor.
         */
        void reserveBelow(uint32_t floor) {
            m_floor = floor;
            if (floor > 0) return;
            m_freeList.insert(m_freeList.end(), m_reserved.begin(), m_reserved.end());
            m_reserved.clear();
        }

        /// 0 when no slots are kept back.
        uint32_t floor() const { return m_floor; }

        /**
         * @brief Exchange everything with another allocator.
         *
         * @param other The allocator to exchange with.
         */
        void swap(SlotAllocator& other) noexcept {
            using std::swap;
            swap(m_slots,      other.m_slots);
            swap(m_freeList,   other.m_freeList);
            swap(m_reserved,   other.m_reserved);
            swap(m_liveCount,  other.m_liveCount);
            swap(m_floor,      other.m_floor);
        }

        /**
         * @brief How many slots are live.
         *
         * @return The live slot count.
         */
        size_t size() const { return m_liveCount; }

        /**
         * @brief How many slots the table has, live or free, with slot 0.
         *
         * @return One past the highest slot.
         */
        size_t extent() const { return m_slots.size(); }

    private:
        /**
         * @brief The state of one slot.
         */
        struct SlotState {
            static constexpr uint32_t FLAG_BIT = uint32_t(1) << 31;
            static constexpr uint32_t GEN_MASK = ~FLAG_BIT;

            uint32_t value    = 0;  ///< Bit 31: whether the slot is live. Bits 0-30: the generation of the handle it holds or last held.
            uint32_t unissued = 0;  ///< Bit 31: whether the slot, which is not live, is kept for revive(). Bits 0-30: the generation of the next handle, which wraps.

            bool     alive() const      { return value & FLAG_BIT; }
            bool     shelved() const    { return unissued & FLAG_BIT; }
            uint32_t generation() const { return value & GEN_MASK; }

            bool issued(uint32_t generation) const { return generation < (unissued & GEN_MASK); }

            /// Occupy the slot under its next generation, and return it.
            uint32_t issue() {
                const uint32_t generation = unissued & GEN_MASK;
                unissued = (generation + 1) & GEN_MASK;
                occupy(generation);
                return generation;
            }

            /// Occupy the slot under @p generation, which it issued before.
            void occupy(uint32_t generation) {
                value = generation | FLAG_BIT;
                unissued &= GEN_MASK;
            }

            /// Free the slot, which keeps its generation.
            void release() {
                value    &= GEN_MASK;
                unissued &= GEN_MASK;
            }

            /// Keep the slot, which is free, for revive().
            void shelve() { unissued |= FLAG_BIT; }
        };

        static_assert(sizeof(SlotState) == 8, "SlotState must be 8 bytes");

    private:
        /**
         * @brief Free the slot of a handle.
         *
         * @param id A live handle. Any other asserts and changes nothing.
         * @return Whether it was live.
         */
        bool release(StorageIndex id) {
            const bool live = VKM_GUARD(
                has(id),
                "SlotAllocator: slot %u is not live at generation %u, so it is not freed",
                id.index,
                id.generation
            );
            if (!live) return false;

            m_slots[id.index].release();
            --m_liveCount;
            return true;
        }

        /**
         * @brief Take the index of a free slot.
         *
         * @param[out] reused Whether the index came from the free list.
         * @return The index.
         */
        uint32_t allocateSlot(bool& reused) {
            while (!m_freeList.empty()) {
                const uint32_t idx = m_freeList.back();
                m_freeList.pop_back();
                if (m_slots[idx].alive() || m_slots[idx].shelved()) continue;
                if (idx < m_floor) {
                    m_reserved.push_back(idx);
                    continue;
                }
                reused = true;
                return idx;
            }

            while (m_slots.size() < m_floor) {
                m_reserved.push_back(static_cast<uint32_t>(m_slots.size()));
                m_slots.push_back({});
            }
            reused = false;
            const uint32_t idx = static_cast<uint32_t>(m_slots.size());
            m_slots.push_back({});
            return idx;
        }

    private:
        std::vector<SlotState> m_slots;
        std::vector<uint32_t>  m_freeList;       ///< Some may be live, claimed by allocateAt() or revive(), or shelved since.
        std::vector<uint32_t>  m_reserved;       ///< The free slots below the floor. Some may be live, as in m_freeList.
        size_t                 m_liveCount = 0;
        uint32_t               m_floor     = 0;
};

} // namespace Vkm::Engine
