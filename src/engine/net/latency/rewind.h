#pragma once

#include <cstdint>
#include <unordered_map>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"
#include "net/latency/sample_track.h"

namespace Vkm::Engine {

/**
 * @brief Remembers where every player was, so that the server can judge a shot at the moment its shooter saw.
 *
 * Anything else is judged against the present.
 */
class NetRewind {
    public:
        /// Remember @p ticks ticks of every player.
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
         * @param entity   The player asked about.
         * @param tick     In the server's ticks. For a moment outside the history the nearest pose kept is given.
         * @param position Filled with where it was.
         * @param rotation Filled with how it was turned.
         * @return False when nothing is remembered for that entity.
         */
        bool poseAt(EntityId entity, double tick, glm::vec3& position, glm::quat& rotation) const;

        /**
         * @brief Forget an entity, as another player may take its slot.
         *
         * @param entity The departed player's entity.
         */
        void forget(EntityId entity);

        void clear() { m_tracks.clear(); }

    private:
        uint32_t m_ticks;

        std::unordered_map<uint32_t, SampleTrack> m_tracks;
};

} // namespace Vkm::Engine
