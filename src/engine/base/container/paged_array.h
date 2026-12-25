#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

#include "vkm_log/assert.h"

namespace Vkm::Engine {

/**
 * @brief An array that grows by whole pages of PAGE elements, so that growing it copies none of the elements it holds.
 *
 * An element keeps its address as long as the array is not shrunk below it.
 */
template <typename T>
class PagedArray {
    public:
        static constexpr uint32_t PAGE_LOG2 = 12;
        static constexpr size_t   PAGE      = size_t{1} << PAGE_LOG2;

        /// Walks the elements in order.
        class ConstIterator {
            public:
                using iterator_category = std::forward_iterator_tag;
                using value_type        = T;
                using difference_type   = std::ptrdiff_t;
                using pointer           = const T*;
                using reference         = const T&;

            public:
                ConstIterator() = default;
                ConstIterator(const PagedArray& array, size_t at) : m_array(&array), m_at(at) {}
                ~ConstIterator() = default;

                ConstIterator(const ConstIterator& other) = default;
                ConstIterator& operator=(const ConstIterator& other) = default;

                ConstIterator(ConstIterator && other) = default;
                ConstIterator& operator=(ConstIterator && other) = default;

            public:
                const T& operator*() const { return (*m_array)[m_at]; }
                const T* operator->() const { return &(*m_array)[m_at]; }

                ConstIterator& operator++() {
                    ++m_at;
                    return *this;
                }

                ConstIterator operator++(int) {
                    ConstIterator was = *this;
                    ++m_at;
                    return was;
                }

                bool operator==(const ConstIterator& other) const { return m_at == other.m_at; }
                bool operator!=(const ConstIterator& other) const { return m_at != other.m_at; }

            private:
                const PagedArray* m_array = nullptr;
                size_t            m_at    = 0;
        };

    public:
        PagedArray() = default;
        ~PagedArray() = default;

        PagedArray(const PagedArray& other) { *this = other; }

        PagedArray& operator=(const PagedArray& other) {
            if (this == &other) return *this;
            resize(other.m_size);
            for (size_t p = 0; p < m_pages.size() && p * PAGE < m_size; ++p) {
                const size_t count = std::min(PAGE, m_size - p * PAGE);
                std::copy(other.m_pages[p].get(), other.m_pages[p].get() + count, m_pages[p].get());
            }
            return *this;
        }

        PagedArray(PagedArray && other) noexcept
            : m_pages(std::move(other.m_pages)), m_size(std::exchange(other.m_size, 0)) {}

        PagedArray& operator=(PagedArray && other) noexcept {
            if (this == &other) return *this;
            m_pages = std::move(other.m_pages);
            m_size  = std::exchange(other.m_size, 0);
            return *this;
        }

    public:
        size_t size() const { return m_size; }
        bool empty() const { return m_size == 0; }

        /// How many elements the present pages hold.
        size_t capacity() const { return m_pages.size() * PAGE; }

        ConstIterator begin() const { return {*this, 0}; }
        ConstIterator end() const { return {*this, m_size}; }

        T& operator[](size_t i) {
            VKM_ASSERT(i < m_size, "An index past a PagedArray's size");
            return m_pages[i >> PAGE_LOG2][i & (PAGE - 1)];
        }

        const T& operator[](size_t i) const {
            VKM_ASSERT(i < m_size, "An index past a PagedArray's size");
            return m_pages[i >> PAGE_LOG2][i & (PAGE - 1)];
        }

        /**
         * @brief Change the size to @p count.
         *
         * Each new element is T{}.
         */
        void resize(size_t count) {
            // A page kept after a shrink still holds old values. A new page is full of T{}.
            const size_t kept = std::min(count, m_pages.size() * PAGE);
            for (size_t i = m_size; i < kept; ++i) m_pages[i >> PAGE_LOG2][i & (PAGE - 1)] = T{};
            extend(count);
        }

        /// Make pages until they hold @p count elements.
        void reserve(size_t count) {
            while (m_pages.size() * PAGE < count) m_pages.push_back(std::make_unique<T[]>(PAGE));
        }

        /**
         * @brief Change the size without writing the new elements, which hold T{} or what they held before a shrink.
         */
        void extend(size_t count) {
            reserve(count);
            m_size = count;
        }

        /// Set the size to @p count and every element to @p value.
        void assign(size_t count, const T& value) {
            resize(count);
            for (size_t i = 0; i < count; ++i) (*this)[i] = value;
        }

        /// Add @p value at the end.
        void push_back(const T& value) {
            resize(m_size + 1);
            (*this)[m_size - 1] = value;
        }

        /**
         * @brief Free the pages that are not needed to hold @p count elements.
         *
         * Those that hold elements always stay.
         */
        void trim(size_t count) {
            const size_t pages = (std::max(count, m_size) + PAGE - 1) >> PAGE_LOG2;
            if (pages < m_pages.size()) m_pages.resize(pages);
        }

        /// Set the size to 0, and keep the pages.
        void clear() { m_size = 0; }

        /**
         * @brief The element at @p i and the contiguous ones after it.
         *
         * @p count receives how many there are, up to the end of the page or of the array.
         */
        const T* run(size_t i, size_t& count) const {
            VKM_ASSERT(i < m_size, "A run past a PagedArray's size");
            count = std::min(PAGE - (i & (PAGE - 1)), m_size - i);
            return &m_pages[i >> PAGE_LOG2][i & (PAGE - 1)];
        }

    private:
        std::vector<std::unique_ptr<T[]>> m_pages;
        size_t                            m_size = 0;
};

} // namespace Vkm::Engine
