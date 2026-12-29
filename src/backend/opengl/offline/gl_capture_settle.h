#pragma once

#include <algorithm>
#include <optional>

namespace Vkm::Engine {

inline constexpr float CAPTURE_REST = 1.0f;  ///< Seconds between a change and the capture after it, and between two refreshes of one capture, so what is dragged keeps its last light.

/**
 * @brief What a capture would be made from, and whether it has stayed the same for CAPTURE_REST.
 *
 * A capture that a world owes behind the loading screen (ArrivalStages::Stage::Captures) does not wait for it.
 *
 * @tparam Source Where and how the capture would be made, comparable for equality.
 */
template <typename Source>
class CaptureSettle {
    public:
        CaptureSettle()  = default;
        ~CaptureSettle() = default;

        CaptureSettle(const CaptureSettle& other) = default;
        CaptureSettle& operator=(const CaptureSettle& other) = default;

        CaptureSettle(CaptureSettle && other) = default;
        CaptureSettle& operator=(CaptureSettle && other) = default;

    public:
        /**
         * @brief Notes what this frame would make the capture from; once a frame.
         *
         * @param now     This frame's source.
         * @param seconds Since the last frame (RenderView::frameSeconds).
         */
        void see(const Source& now, float seconds) {
            if (now == m_last) {
                m_still = std::min(m_still + seconds, CAPTURE_REST);
            } else {
                m_last  = now;
                m_still = 0.0f;
            }
        }

        /// Whether it has stayed the same for CAPTURE_REST.
        bool settled() const { return m_still >= CAPTURE_REST; }

        /// Whether play is to make the capture last made from @p made: at once where it never was, and once settled where it was made from another source.
        bool isDue(const std::optional<Source>& made) const { return !made || (!(*made == m_last) && settled()); }

        /// The last source seen.
        const Source& last() const { return m_last; }

    private:
        Source m_last{};
        float  m_still = 0.0f;  ///< Seconds m_last has stayed the same, up to CAPTURE_REST.
};

} // namespace Vkm::Engine
