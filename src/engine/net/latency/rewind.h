#pragma once

#include <cstdint>
#include <unordered_map>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"
#include "net/latency/sample_track.h"

namespace Vkm::Engine {

/**
 * @brief Remembers where every player was, and what carries them, so that the server can judge a shot at the moment its shooter saw.
 *
 * Anything else is judged against the present.
 */
class NetRewind {
    public:
        /// Remember @p ticks ticks of each.
        explicit NetRewind(uint32_t ticks) : m_ticks(ticks) {}
        ~NetRewind() = default;

        NetRewind(const NetRewind& other) = delete;
        NetRewind& operator=(const NetRewind& other) = delete;

        NetRewind(NetRewind && other) = default;
        NetRewind& operator=(NetRewind && other) = default;

    public:
        /// Remember where @p entity was at the server's tick @p tick, and its body's Rigidbody::teleports, so that no pose between two across a jump is made up.
        void record(
            EntityId entity,
            uint32_t tick,
            const glm::vec3& position,
            const glm::quat& rotation,
            uint8_t teleports
        );

        /**
         * @brief Find where an entity was at a moment, which may fall between two ticks.
         *
         * @param entity   The one asked about.
         * @param tick     In the server's ticks. For a moment outside the history the nearest pose kept is given.
         * @param position Filled with where it was. Left as it is when nothing is remembered for that entity.
         * @param rotation Filled with how it was turned, or left as it is.
         */
        void poseAt(EntityId entity, double tick, glm::vec3& position, glm::quat& rotation) const;

        /// Forget whoever was not remembered at @p tick, the newest.
        void dropGone(uint32_t tick);

        void clear() { m_tracks.clear(); }

    private:
        uint32_t m_ticks;

        std::unordered_map<uint64_t, SampleTrack> m_tracks;  ///< By the whole id, as a slot is used again.
};

} // namespace Vkm::Engine
