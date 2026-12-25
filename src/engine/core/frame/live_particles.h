#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/random.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief One live particle, with what its emitter's ranges drew for it at birth.
 */
struct Particle {
    glm::vec3 position{0.0f};     ///< World space.
    glm::vec3 velocity{0.0f};     ///< World space.
    float     age        = 0.0f;  ///< Seconds since spawn.
    float     lifetime   = 1.0f;  ///< Seconds.
    float     size       = 0.0f;  ///< Half its width at birth; the size curve scales it over its life.
    float     angle      = 0.0f;  ///< Radians it was born turned by.
    float     spin       = 0.0f;  ///< Radians a second it turns.
    uint32_t  frame      = 0;     ///< The sheet frame it was born on (ParticleEmitter::randomFrame).
    float     trailClock = 0.0f;  ///< Seconds since its trail last took a point.
    uint32_t  trailCount = 0;     ///< Points its trail holds, newest first.
};

/**
 * @brief Every emitter's live particles: ParticleSystem's product each frame.
 *
 * Kept off the ParticleEmitter component, so an undo or a snapshot neither copies nor rewinds them.
 */
struct LiveParticles {
    static constexpr uint32_t TRAIL_POINTS = 12;  ///< Points a particle's trail keeps, its own position aside.

    struct Pool {
        EntityId              emitter;
        std::vector<Particle> particles;  ///< In the order they were born, oldest first.

        std::vector<glm::vec3> trails;  ///< A Trail emitter's history: TRAIL_POINTS a particle, newest first.

        float     spawnAccumulator = 0.0f;   ///< Fractional spawns carried to the next frame.
        float     meterAccumulator = 0.0f;   ///< The same for spawns by distance.
        glm::vec3 lastOrigin{0.0f};          ///< Where the emitter was the step before.
        bool      placed           = false;  ///< Whether lastOrigin holds anything yet.
        uint8_t   teleports        = 0;      ///< Its body's Rigidbody::teleports then.
        bool      fired            = false;  ///< Whether it has given off a particle.
        bool      toldFull         = false;  ///< Whether the log has said that it is full (ParticleEmitter::MAX_PARTICLES).
        uint64_t  seen             = 0;      ///< The last simulation step that found its emitter.
        float     lasts            = 0.0f;   ///< Where no particle is made (ParticleSystem::setUnseen): the seconds until the last one that was due would have died, at the latest.

        bool      previewFired = false;  ///< While a host previews it (HostChrome::EffectPreview): its burst played, and how long it has lain finished before it starts over.
        float     previewRest  = 0.0f;

        Math::Rng rng;  ///< Its own, seeded from its emitter's entity, so that what it draws does not depend on the other emitters or on the threads.

        /**
         * @brief The trail points of particle @p index, newest first.
         *
         * @param index Its place in particles, in a Trail emitter's pool.
         * @return Its first point; particles[index].trailCount of them are filled.
         */
        const glm::vec3* trailOf(size_t index) const { return trails.data() + index * TRAIL_POINTS; }
    };

    std::unordered_map<uint32_t, Pool> pools;  ///< By emitter entity slot.

    /**
     * @brief The pool of @p emitter, or null when it has none.
     *
     * @param emitter An entity carrying a ParticleEmitter.
     * @return Its pool, or null.
     */
    const Pool* poolOf(EntityId emitter) const {
        const auto found = pools.find(emitter.slot());
        if (found == pools.end() || found->second.emitter != emitter) return nullptr;
        return &found->second;
    }
};

} // namespace Vkm::Engine
