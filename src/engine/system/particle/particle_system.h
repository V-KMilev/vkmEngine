#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "base/math/random.h"
#include "core/system.h"
#include "ecs/component/effect/particle_emitter.h"
#include "core/frame/live_particles.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief Simulates the particles of every ParticleEmitter, on the CPU and in world space.
 * While the world stands still, a host can ask for a preview (HostChrome::effectPreview). It runs on the frame's time and changes nothing in the scene.
 */
class ParticleSystem : public System {
    public:
        ParticleSystem() = default;
        ~ParticleSystem() override = default;

        ParticleSystem(const ParticleSystem& other) = delete;
        ParticleSystem& operator=(const ParticleSystem& other) = delete;

        ParticleSystem(ParticleSystem && other) = delete;
        ParticleSystem& operator=(ParticleSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        static constexpr uint64_t SEED         = 0x9E3779B97F4A7C15ULL;  ///< What m_rng starts from in each world.
        static constexpr float    PREVIEW_REST = 0.6f;                   ///< How long a finished effect waits before its preview starts again, in seconds.

        /// Where new particles start.
        struct Origin {
            glm::vec3 position;
            glm::mat3 frame;     ///< The emitter's world rotation.
            glm::vec3 velocity;  ///< Added to the velocity that the shape gives.
        };

    private:
        /// Remove every particle and seed the generator again.
        void restart();

        /// Simulate the particles of emitter @p id for @p dt seconds, make the new ones that are due, and end the emitter if it is finished.
        void runEmitter(
            FrameContext& ctx,
            EntityId id,
            ParticleEmitter& emitter,
            const Transform& transform,
            float dt
        );

        /**
         * @brief Simulate the particles in @p pool for @p dt seconds: forces, collisions, age and trails.
         *
         * @param ctx     Gives the scene whose bodies the particles can hit.
         * @param id      The emitter's entity, which its own particles never hit.
         * @param emitter The settings.
         * @param pool    The particles. One that died is removed.
         * @param dt      Seconds to simulate.
         */
        void step(
            FrameContext& ctx,
            EntityId id,
            const ParticleEmitter& emitter,
            LiveParticles::Pool& pool,
            float dt
        );

        /**
         * @brief Make the burst of @p emitter at @p origin. What does not fit under the emitter's cap is dropped.
         */
        void fireBurst(LiveParticles::Pool& pool, ParticleEmitter& emitter, const Origin& origin);

        /**
         * @brief Make one particle of @p emitter in @p pool.
         *
         * @param pool    The emitter's particles.
         * @param emitter The settings that the particle is drawn from.
         * @param origin  Where it starts.
         * @param age     Seconds. Above 0 for one that was due before the end of the step.
         * @return False when the emitter is full.
         */
        bool spawn(
            LiveParticles::Pool& pool,
            const ParticleEmitter& emitter,
            const Origin& origin,
            float age
        );

        /// Mark a finished emitter for destruction when its destroyWhenSpent is set. In a preview it starts again instead, after PREVIEW_REST.
        void retire(EntityId id, const ParticleEmitter& emitter, LiveParticles::Pool& pool, float dt);

    private:
        Math::Rng m_rng{SEED};  ///< Seeded again for each world, so that a world loaded again draws the same numbers. Math::Random::rng() is seeded from the clock.

        LiveParticles m_live;
        uint64_t      m_step  = 0;    ///< The number of the current step, stored in a pool's `seen`.
        uint64_t      m_epoch = 0;    ///< The Scene::epoch() that the pools belong to.
        double        m_time  = 0.0;  ///< The seconds simulated in this world. In a float, a frame's time would be lost after some days.

        bool     m_previewing      = false;  ///< Whether the last update played a preview.
        uint64_t m_previewRestarts = 0;      ///< The host's count of restarts at the last update.

        std::vector<EntityId> m_spent;  ///< The finished emitters of this update.

        QueryParts m_struck;  ///< The colliders that the current emitter's particles can hit.
};

} // namespace Vkm::Engine
