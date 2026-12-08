#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/frame/frame_lows.h"
#include "core/frame/frame_times.h"
#include "ecs/component/ui/ui_stats.h"
#include "vkm_network/link.h"

namespace Vkm::Engine {

/**
 * @brief What the frames of the last whole second held, and the lows of the latest frames, as a UIStats and the frame-rate readout show them.
 *
 * The reads change as a second closes, so the text changes once a second, and they are written only when asked for.
 */
class StatsWindow {
    public:
        static constexpr double SECONDS    = 1.0;        ///< How long a window lasts: a frame rate counts the frames of a second.
        static constexpr size_t LOW_FRAMES = LOW01_PER;  ///< The frames the lows are of: the fewest whose slowest 0.1% is a whole frame.

        /// One frame, as the window counts it.
        struct Frame {
            double        seconds = 0.0;    ///< How long it lasted on the clock (Clock::deltaTime). One of no time is not counted.
            FrameTimes    times;            ///< What the frame thread and the GPU spent (FrameContext::times).
            Network::Link link;             ///< The link to the server while a client plays (NetSession::link); all zero otherwise.
            bool          covered = false;  ///< The loading screen hid it (SceneChange::covered): it is in no low, and the lows start again after it.
        };

    public:
        StatsWindow() = default;
        ~StatsWindow() = default;

        StatsWindow(const StatsWindow& other) = default;
        StatsWindow& operator=(const StatsWindow& other) = default;

        StatsWindow(StatsWindow && other) = default;
        StatsWindow& operator=(StatsWindow && other) = default;

    public:
        /// Count @p frame, and close the window once it holds a second.
        void add(const Frame& frame);

        /**
         * @brief Write the text of @p reads, as the window that closed last held them, into @p text in place of what it held.
         *
         * @param reads   Each shows as its label and its value, such as "FPS 144", in this order. One that nothing measured is left out.
         * @param stacked One read on each line, not two spaces between them.
         * @param text    Empty until a window has closed. A string kept from frame to frame allocates nothing once it is long enough.
         */
        void write(const std::vector<UIStats::Read>& reads, bool stacked, std::string& text) const;

    private:
        static constexpr size_t READS = static_cast<size_t>(UIStats::Read::Count);

        /// What the open window has added up.
        struct Sums {
            uint32_t frames       = 0;
            double   seconds      = 0.0;
            double   worked       = 0.0;
            uint32_t workedTimes  = 0;  ///< The frames that measured the frame thread.
            double   gpu          = 0.0;
            uint32_t gpuTimes     = 0;
            double   latency      = 0.0;
            uint32_t latencyTimes = 0;
        };

    private:
        /// Keep each read's value from what the open window holds, and open the next.
        void close();

    private:
        Sums                                     m_open;
        std::array<float, LOW_FRAMES>            m_latest{};     ///< The seconds of the latest frames counted, the oldest written over first.
        uint64_t                                 m_counted = 0;  ///< The frames counted for the lows since the loading screen last hid one.
        Network::Link                            m_link;         ///< The newest frame's.
        uint64_t                                 m_taken   = 0;  ///< Link::packetsTaken as the last window closed.
        uint64_t                                 m_missed  = 0;  ///< Link::packetsMissed as the last window closed.
        std::array<std::optional<double>, READS> m_closed;       ///< Each read's value as the last window closed, in the unit it shows in; empty where nothing measured it.
};

} // namespace Vkm::Engine
