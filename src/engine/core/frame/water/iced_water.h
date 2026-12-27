#pragma once

#include "ecs/component/landscape/water.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

struct Collider;

class Scene;

/**
 * @brief A Water as the cold has left it (WeatherGround::ice).
 */
struct IcedWater {
    static constexpr float CLOSED = 0.5f;  ///< Frozen this far, ice covers all of it and carries what stands there. From here on it only grows thicker.

    Water moves;          ///< The water with what still moves of it: waves, ripples, flow and foam die down as it closes.
    float frozen = 0.0f;  ///< 0 open to 1 under thick ice.

    /**
     * @brief A water as it lies in the cold.
     *
     * @param water As its entity has it. The more waves it takes, the later it freezes, and the open sea never does.
     * @param ice   How far still water is frozen over (WeatherGround::ice).
     * @return The water with what still moves of it.
     */
    static IcedWater of(const Water& water, float ice);
};

/**
 * @brief Whether a collider stops what meets it now.
 *
 * @param scene    The scene that holds its entity.
 * @param entity   The collider's entity. On a Water, a collider that is no trigger is its ice, which is there while the water is closed (IcedWater::CLOSED). That of a Dynamic body, such as a crate with a tank in it, is the body's own.
 * @param collider The collider, or null for none.
 * @return False for one that is off, too.
 */
bool collidesNow(const Scene& scene, EntityId entity, const Collider* collider);

} // namespace Vkm::Engine
