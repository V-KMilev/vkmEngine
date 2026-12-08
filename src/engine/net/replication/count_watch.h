#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief Watches a replicated count and says how far it rose since the last look.
 *
 * The first value seen is never a rise, and neither is a fall.
 */
class CountWatch {
    public:
        CountWatch() = default;
        ~CountWatch() = default;

        CountWatch(const CountWatch& other) = default;
        CountWatch& operator=(const CountWatch& other) = default;

        CountWatch(CountWatch && other) = default;
        CountWatch& operator=(CountWatch && other) = default;

    public:
        /**
         * @brief Take the count as it is now, and say how far it rose since the last look.
         *
         * @param now The count as this end was last told.
         * @return The rise. Zero the first time, and after a fall.
         */
        uint32_t rise(uint32_t now) {
            const uint32_t risen = m_watched && now > m_seen ? now - m_seen : 0;
            m_seen    = now;
            m_watched = true;
            return risen;
        }

    private:
        uint32_t m_seen    = 0;
        bool     m_watched = false;  ///< A value has been seen.
};

} // namespace Vkm::Engine
