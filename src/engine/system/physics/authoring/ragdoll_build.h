#pragma once

#include <cstdint>

#include "ecs/entity.h"
#include "ecs/component/physics/ragdoll.h"
#include "resource/asset/skeleton_asset.h"

namespace Vkm::Engine {

class Scene;

/// How the mass of a ragdoll is shared among its bones.
enum class RagdollWeighing : uint8_t {
    Person,  ///< As in a human body, by the names of the bones.
    Volume,  ///< By the volume of each body, for any other rig.
};

/**
 * @brief The proportions and the weight of a ragdoll (docs/physics/using.md, "Ragdolls").
 */
struct RagdollSettings {
    float thickness = 0.22f;  ///< The radius of each bone's capsule, as a share of the bone's length.

    RagdollWeighing weighing = RagdollWeighing::Person;

    float mass = 70.0f;  ///< The total mass.

    float muscle = 0.4f;  ///< How much of its pose the body keeps when it goes limp, from 0 to 1, as a share of the torque that would hold each limb straight out (Joint::holdTorque).
};

/**
 * @brief Make bodies and joints in the shape of @p rig, and add a Ragdoll component for them.
 *
 * It replaces a Ragdoll that the entity has.
 *
 * @param scene     The scene to make the bodies in.
 * @param rigEntity Gets the Ragdoll, and a child with the bodies. It must not be scaled.
 * @param rig       The skeleton to copy.
 * @param settings  The proportions and the weight.
 * @return How many bodies were made; 0 when the entity has no Transform or no bone of the rig is long enough.
 */
uint32_t buildRagdoll(
    Scene& scene,
    EntityId rigEntity,
    const SkeletonAsset& rig,
    const RagdollSettings& settings = {}
);

/**
 * @brief Destroy a ragdoll's bodies and remove the component.
 *
 * @param scene     Holds the ragdoll.
 * @param rigEntity Has the Ragdoll.
 */
void clearRagdoll(Scene& scene, EntityId rigEntity);

} // namespace Vkm::Engine
