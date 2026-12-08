#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Vkm::Engine {

/**
 * @brief A short history of where one entity was, kept by tick.
 *
 * Its owner drops what it needs no more (dropBefore).
 */
class SampleTrack {
    public:
        /// One moment of the history.
        struct Sample {
            uint32_t  tick = 0;
            glm::vec3 position{0.0f};
            glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
            uint32_t  run  = 0;                          ///< The motion it is of. Two samples of different runs are not blended, as a jump is between them.
        };

    public:
        SampleTrack() = default;
        ~SampleTrack() = default;

        SampleTrack(const SampleTrack& other) = default;
        SampleTrack& operator=(const SampleTrack& other) = default;

        SampleTrack(SampleTrack && other) = default;
        SampleTrack& operator=(SampleTrack && other) = default;

    public:
        /**
         * @brief Remember a pose.
         *
         * It takes the place of one of the same tick, as a world can change while its time stands. One older than the newest is dropped, as poseAt() relies on their order.
         *
         * @param tick     The moment the sample describes.
         * @param position Where the entity was then.
         * @param rotation How it was turned then.
         * @param run      See Sample::run.
         */
        void record(uint32_t tick, const glm::vec3& position, const glm::quat& rotation, uint32_t run) {
            if (!m_samples.empty() && tick < m_samples.back().tick) return;
            if (!m_samples.empty() && tick == m_samples.back().tick) m_samples.pop_back();
            m_samples.push_back({tick, position, rotation, run});
        }

        /// Drop every sample that no pose at @p tick or later is made of.
        void dropBefore(double tick) {
            while (m_samples.size() > 1 && static_cast<double>(m_samples[1].tick) <= tick) m_samples.pop_front();
        }

        /**
         * @brief Find where the entity was at a moment, which may fall between two samples.
         *
         * Outside the history the nearest sample is given, and between two with a jump between them the earlier one.
         *
         * @param tick     The moment wanted. A tick count outgrows a float's precision.
         * @param position Filled with the pose's position.
         * @param rotation Filled with the pose's rotation.
         * @return False when no sample is remembered.
         */
        bool poseAt(double tick, glm::vec3& position, glm::quat& rotation) const {
            if (m_samples.empty()) return false;

            const auto to = std::upper_bound(
                m_samples.begin(),
                m_samples.end(),
                tick,
                [](double moment, const Sample& sample) { return moment < static_cast<double>(sample.tick); }
            );
            if (to == m_samples.begin() || to == m_samples.end()) {
                const Sample& nearest = to == m_samples.end() ? m_samples.back() : m_samples.front();
                position = nearest.position;
                rotation = nearest.rotation;
                return true;
            }

            // A jump is drawn as a cut, at the moment of the sample after it.
            const Sample& from = *(to - 1);
            if (from.run != to->run) {
                position = from.position;
                rotation = from.rotation;
                return true;
            }
            const double  past = (tick - static_cast<double>(from.tick)) / static_cast<double>(to->tick - from.tick);
            const float   at   = static_cast<float>(past);
            // A blend of two equal values can round off them, which moves what stands still.
            position = from.position;
            rotation = from.rotation;
            if (to->position != from.position) position = glm::mix(from.position, to->position, at);
            // A linear blend is faster in the middle of a turn.
            if (to->rotation != from.rotation) rotation = glm::slerp(from.rotation, to->rotation, at);
            return true;
        }

        /// The oldest sample that is still remembered, or null when there is none.
        const Sample* oldest() const { return m_samples.empty() ? nullptr : &m_samples.front(); }

        /// The newest sample, or null when there is none.
        const Sample* latest() const { return m_samples.empty() ? nullptr : &m_samples.back(); }

    private:
        std::deque<Sample> m_samples;  ///< Oldest first.
};

} // namespace Vkm::Engine
