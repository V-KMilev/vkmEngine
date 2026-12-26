#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "ecs/component/scene/transform.h"
#include "io/scene/entity_mapping.h"
#include "net/latency/sample_track.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief The clock that a client draws the server's world by, a little behind the server's own, and where the server said each entity was, so that a pose is known on both sides of the moment drawn.
 *
 * An entity is named by the server's slot, as what is said of it comes before it is made here.
 */
class NetInterpolation {
    public:
        static constexpr float MAX_DILATION = 0.1f;  ///< A look: a drawn clock a tenth faster or slower than real time is not seen.

    public:
        /// Draw a session of @p tickRate ticks a second.
        explicit NetInterpolation(uint32_t tickRate) : m_tickRate(tickRate) {}
        ~NetInterpolation() = default;

        NetInterpolation(const NetInterpolation& other) = delete;
        NetInterpolation& operator=(const NetInterpolation& other) = delete;

        NetInterpolation(NetInterpolation && other) = default;
        NetInterpolation& operator=(NetInterpolation && other) = default;

    public:
        /**
         * @brief Record what a snapshot says of where an entity is.
         *
         * What it leaves out is as it was last said.
         *
         * @param slot  The server's slot of the entity.
         * @param tick  The server tick the snapshot names.
         * @param at    Where the snapshot puts it.
         * @param jumps How often it was put somewhere else at once. A change is drawn as a cut.
         * @param here  Where this end has the entity, or null when it is not made yet. Read for its first pose.
         */
        void record(
            uint32_t slot,
            uint32_t tick,
            const std::optional<Transform>& at,
            std::optional<uint8_t> jumps,
            const Transform* here
        );

        /**
         * @brief Note that the entity at the server's @p slot has ended.
         *
         * What is recorded from now on is of another one.
         */
        void end(uint32_t slot);

        /**
         * @brief Forget where an entity was that ended (end()), once it is not drawn any more.
         *
         * The poses of the next one in its slot stay.
         *
         * @param slot The server's slot of the entity.
         */
        void forget(uint32_t slot);

        /**
         * @brief Note that a snapshot has just arrived, also one that names no entity.
         *
         * It measures the jitter, and the delay grows with that.
         *
         * @param tick The server tick the snapshot's header names.
         */
        void heard(uint32_t tick);

        /**
         * @brief How far behind the server's clock to draw: one snapshot and twice the measured jitter, and NET_SNAPSHOTS_BEHIND at the least.
         *
         * @return In ticks.
         */
        float delayTicks() const;

        /// Move the clocks on by a frame of @p deltaTime real seconds.
        void advance(float deltaTime);

        /**
         * @brief Put every entity where it was at the moment being drawn.
         *
         * @param scene The world to write into.
         * @param drawn Gives the entity here for a slot of the server's, or none when this end places it itself.
         */
        void pose(Scene& scene, const EntityResolver& drawn);

        /**
         * @brief Find where the server had an entity at @p tick, which dropBefore() must have kept.
         *
         * @param slot The server's slot of the entity.
         * @param tick The moment, in the server's ticks.
         * @param at   Its position and rotation are written, unless the server has never moved the entity.
         */
        void poseAt(uint32_t slot, double tick, Transform& at) const;

        /// Forget every pose that no moment at @p tick or later is made of.
        void dropBefore(double tick);

        void clear() { *this = NetInterpolation{m_tickRate}; }

        size_t tracked() const { return m_tracks.size(); }

        /// Whether the server has moved the entity at its @p slot since this end first had it.
        bool hasMoved(uint32_t slot) const {
            const auto found = m_tracks.find(slot);
            return found != m_tracks.end() && found->second.hasMoved;
        }

        /**
         * @brief The server tick being drawn, with its fraction.
         *
         * It stands at the first tick heard until the delay has passed. A float could not hold half a tick past 2^22 ticks.
         *
         * @return In server ticks.
         */
        double renderTick() const { return std::max(m_renderTick, static_cast<double>(m_firstTick)); }

        /// Whether a snapshot has been heard, so the render clock runs.
        bool started() const { return m_started; }

        /// The newest server tick a snapshot named, or zero before any has arrived.
        uint32_t heardTick() const { return m_heardTick; }

        /**
         * @brief How far behind the newest snapshot the world is drawn now.
         *
         * @return In ticks; zero before any snapshot has arrived.
         */
        float behindTicks() const {
            return m_started ? static_cast<float>(static_cast<double>(m_heardTick) - renderTick()) : 0.0f;
        }

    private:
        /// Where the server said that the entities of one slot were.
        struct Track {
            SampleTrack history;
            uint32_t    run      = 0;      ///< Of the next sample (SampleTrack::Sample::run). Each jump and each new entity begins another.
            uint8_t     jumps    = 0;      ///< As last said.
            bool        hasMoved = false;  ///< Whether the server has said another pose than the first one here.
        };

        /// Whether the entity at @p slot is a bone of an inactive ragdoll, which the animation poses, as last marked.
        bool isPosed(uint32_t slot) const { return slot < m_posed.size() && m_posed[slot]; }

    private:
        uint32_t m_tickRate;

        std::unordered_map<uint32_t, Track> m_tracks;  ///< By the server's slot.

        std::vector<bool> m_posed;  ///< By slot here. Marked again in each call that reads it.

        double   m_renderTick = 0.0;    ///< The delay behind the server's clock, also before the first tick heard.
        uint32_t m_firstTick  = 0;      ///< The first tick heard.
        double   m_seconds    = 0.0;    ///< The real time that advance() has added up.
        double   m_heardAt    = 0.0;    ///< When the newest snapshot arrived.
        uint32_t m_heardTick  = 0;      ///< The tick it named.
        float    m_jitter     = 0.0f;   ///< How far an arrival is from its due time, smoothed, in seconds.
        bool     m_started    = false;  ///< Whether a snapshot has been heard.
};

} // namespace Vkm::Engine
