#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"
#include "net/latency/sample_track.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Draws the entities that only the server simulates, a little behind the server's clock, so that a pose is known on both sides of the moment drawn.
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
         * @brief Record where the server says an entity is.
         *
         * @param entity   The entity described. When its slot held another entity before, a new track is started.
         * @param tick     The server tick the snapshot names.
         * @param position As the snapshot gave it, before any smoothing.
         * @param rotation As the snapshot gave it.
         */
        void record(EntityId entity, uint32_t tick, const glm::vec3& position, const glm::quat& rotation);

        /**
         * @brief Note that a snapshot has just arrived, also one that names no entity. It measures the jitter, and the delay grows with that.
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

        /**
         * @brief Put back the transform the server last confirmed, for each entity that has one. Call it before a snapshot is applied, because what that leaves out is the same as last time.
         *
         * @param scene The world the snapshot is about to be read into.
         */
        void restoreConfirmed(Scene& scene);

        /**
         * @brief Move every tracked entity to where it was at the moment being drawn.
         *
         * @param scene     The world to write into.
         * @param deltaTime Real seconds since the last frame.
         */
        void apply(Scene& scene, float deltaTime);

        /**
         * @brief Stop drawing an entity with the delay, or resume. Its track is kept, as the only record of what the server last said.
         *
         * @param entity The body this end has started or stopped predicting.
         * @param paused False to resume.
         */
        void setPaused(EntityId entity, bool paused);

        /// Stop tracking @p entity, as it has left the world.
        void forget(EntityId entity);

        void clear() { *this = NetInterpolation{m_tickRate}; }

        size_t tracked() const { return m_tracks.size(); }

        /**
         * @brief The server tick being drawn, with its fraction. A float could not hold half a tick past 2^22 ticks.
         *
         * @return In server ticks.
         */
        double renderTick() const { return m_renderTick; }

        /// Whether a snapshot has been heard, so the render clock runs.
        bool started() const { return m_started; }

        /**
         * @brief How far behind the newest snapshot the world is drawn now.
         *
         * @return In ticks; zero before any snapshot has arrived.
         */
        float behindTicks() const {
            return m_started ? static_cast<float>(static_cast<double>(m_heardTick) - m_renderTick) : 0.0f;
        }

    private:
        /// One entity's samples, and whether this end draws it some other way.
        struct Track {
            EntityId    entity;  ///< The entity the samples are of, as its slot can be used again.
            SampleTrack history;
            bool        paused = false;
        };

        /// Whether the entity at @p slot is a bone of an inactive ragdoll, which the animation poses, as last marked.
        bool isPosed(uint32_t slot) const { return slot < m_posed.size() && m_posed[slot]; }

    private:
        uint32_t m_tickRate;

        std::unordered_map<uint32_t, Track> m_tracks;

        std::vector<bool> m_posed;  ///< By slot. Marked again in each call that reads it.

        double   m_renderTick = 0.0;
        double   m_seconds    = 0.0;    ///< The real time that apply() has added up.
        double   m_heardAt    = 0.0;    ///< When the newest snapshot arrived.
        uint32_t m_heardTick  = 0;      ///< The tick it named.
        float    m_jitter     = 0.0f;   ///< How far an arrival is from its due time, smoothed, in seconds.
        bool     m_started    = false;  ///< Whether a snapshot has been heard.
};

} // namespace Vkm::Engine
