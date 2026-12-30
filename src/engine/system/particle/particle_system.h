#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "core/system.h"
#include "ecs/component/effect/particle_emitter.h"
#include "core/frame/live_particles.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief Simulates the particles of every ParticleEmitter, on the CPU and in world space.
 *
 * While the world stands still, an authoring host has a preview (HostChrome::effectPreview). It runs on the frame's time and changes nothing in the scene.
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

        /**
         * @brief Makes no particle from now on, for a host that shows none.
         *
         * An emitter's entity still ends (ParticleEmitter::destroyWhenSpent), when the last particle would have died at the latest.
         */
        void setUnseen() { m_unseen = true; }

    private:
        static constexpr uint64_t SEED         = 0x9E3779B97F4A7C15ULL;  ///< What each pool's generator starts from, on a stream of its emitter's entity.
        static constexpr float    PREVIEW_REST = 0.6f;                   ///< How long a finished effect waits before its preview starts again, in seconds.

        /// Where new particles start.
        struct Origin {
            glm::vec3 position;
            glm::mat3 frame;     ///< The emitter's world rotation.
            glm::vec3 velocity;  ///< Added to the velocity that the shape gives.
        };

        /// An emitter that runs in this update.
        struct Running {
            EntityId             id;
            ParticleEmitter*     emitter   = nullptr;
            const Transform*     transform = nullptr;
            LiveParticles::Pool* pool      = nullptr;
            bool                 chosen    = false;  ///< Whether a preview plays it as one of its roots (HostChrome::EffectPreview).
            bool                 spent     = false;  ///< Whether it is finished and to be destroyed.
        };

    private:
        /// Remove every particle, and with it each emitter's generator.
        void restart();

        /**
         * @brief Simulate the particles of @p run for @p dt seconds, make the new ones that are due, and mark the emitter if it is finished.
         *
         * A hidden emitter loses its particles and makes none. Its pool stays, because that knows whether the emitter has fired.
         *
         * It writes only @p run, its emitter, its pool and @p struck.
         */
        void runEmitter(FrameContext& ctx, Running& run, QueryParts& struck, float dt) const;

        /**
         * @brief Simulate the particles in @p pool for @p dt seconds: forces, collisions, age and trails.
         *
         * @param ctx     Gives the scene whose bodies the particles can hit.
         * @param id      The emitter's entity, which its own particles never hit.
         * @param emitter The settings.
         * @param air     How fast the air moves there, in m/s. The emitter's drag slows a particle toward it.
         * @param pool    The particles. One that died is removed.
         * @param struck  Scratch: the colliders that the particles can hit.
         * @param dt      Seconds to simulate.
         */
        void step(
            FrameContext& ctx,
            EntityId id,
            const ParticleEmitter& emitter,
            const glm::vec3& air,
            LiveParticles::Pool& pool,
            QueryParts& struck,
            float dt
        ) const;

        /**
         * @brief Fire the burst of @p run at @p origin if it is due, as burstOnStart and `bursting` say.
         *
         * In a preview it is due each time a chosen effect starts over, whatever they say.
         *
         * @return False when the emitter was full before the burst was whole. The rest of it is dropped.
         */
        bool fireBurst(const Running& run, const Origin& origin) const;

        /**
         * @brief Make one particle of @p emitter in @p pool.
         *
         * On a host that shows none (setUnseen), it only notes how long the particle could have lived.
         *
         * @param pool    The emitter's particles.
         * @param emitter The settings that the particle is drawn from.
         * @param origin  Where it starts.
         * @param age     Seconds. Above 0 for one that was due before the end of the step.
         * @return False when the emitter is full: it holds ParticleEmitter::MAX_PARTICLES.
         */
        bool spawn(
            LiveParticles::Pool& pool,
            const ParticleEmitter& emitter,
            const Origin& origin,
            float age
        ) const;

        /**
         * @brief Whether a finished emitter is to be destroyed: when its destroyWhenSpent is set.
         *
         * In a preview it starts again instead, after PREVIEW_REST.
         */
        bool retire(const ParticleEmitter& emitter, LiveParticles::Pool& pool, float dt) const;

    private:
        LiveParticles m_live;
        uint64_t      m_step  = 0;    ///< The number of the current step, stored in a pool's `seen`.
        uint64_t      m_epoch = 0;    ///< The Scene::epoch() that the pools belong to.
        double        m_time  = 0.0;  ///< The seconds simulated in this world. In a float, a frame's time would be lost after some days.

        bool     m_unseen          = false;  ///< Set by setUnseen().
        bool     m_previewing      = false;  ///< Whether the last update played a preview.
        uint64_t m_previewRestarts = 0;      ///< The host's count of restarts at the last update.

        std::vector<Running>    m_running;
        std::vector<QueryParts> m_struck;  ///< For each of m_running, by its place: the colliders that its particles can hit. The list never shrinks, so their buffers are kept.
};

} // namespace Vkm::Engine
