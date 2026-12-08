#pragma once

#include <cstdint>

#include "io/project/tick_rate.h"
#include "net/latency/timing.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

constexpr uint32_t NET_QUEUE_DEPTH_BITS = bitsFor(queueMost(Config::MAX_TICK_RATE));  ///< For how low a client's command queue ran, in a snapshot.

/**
 * @brief Decides how fast a client turns wall time into ticks, so that the server's queue of its commands neither runs empty nor grows deep.
 *
 * Only the number of ticks a second changes, never their length.
 *
 * It steers the answer of NetCommandBuffer::settle toward target().
 */
class NetPacing {
    public:
        static constexpr float MAX_DILATION = 0.05f;  ///< The most the client is sped up or slowed down, as a fraction.

    public:
        NetPacing() = default;
        ~NetPacing() = default;

        NetPacing(const NetPacing& other) = default;
        NetPacing& operator=(const NetPacing& other) = default;

        NetPacing(NetPacing && other) = default;
        NetPacing& operator=(NetPacing && other) = default;

    public:
        /**
         * @brief Take one snapshot's reading of the queue.
         *
         * @param lowWater  The fewest commands waiting at any tick since the previous snapshot (NetCommandBuffer::settle).
         * @param roundTrip In seconds; zero before one is measured.
         * @param tickRate  Ticks a second.
         */
        void report(uint32_t lowWater, float roundTrip, uint32_t tickRate);

        /**
         * @brief How much faster than wall time to run ticks.
         *
         * @return A factor within MAX_DILATION of one, and exactly one before anything has been reported.
         */
        float scale() const { return m_scale; }

        /// The smoothed low water, in commands.
        float depth() const { return m_depth; }

        /// The low water the client steers toward, in commands; zero before anything has been reported.
        float target() const { return m_target; }

        void clear() { *this = NetPacing{}; }

    private:
        float m_depth   = 0.0f;
        float m_target  = 0.0f;
        float m_spread  = 0.0f;  ///< The smoothed distance of a reading from m_depth.
        float m_drift   = 0.0f;  ///< The integral part, which makes up for a clock that drifts.
        float m_scale   = 1.0f;
        bool  m_started = false;
};

} // namespace Vkm::Engine
