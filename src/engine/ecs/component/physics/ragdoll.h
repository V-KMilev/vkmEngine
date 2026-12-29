#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief One bone of a ragdoll, and the body that stands for it.
 *
 * `bodyFromBone` contains the rig's scale, so a rig that changes scale needs its ragdoll built again.
 */
struct RagdollBone {
    int32_t   bone         = -1;
    EntityId  body{};
    glm::mat4 bodyFromBone = glm::mat4(1.0f);
    bool      posed        = false;            ///< Whether the animation placed the body in the last tick. Not saved.
};

/**
 * @brief Lets the physics move a rig, or the animation.
 *
 * While `active` is false the bodies are kinematic and follow the animation.
 *
 * While it is true they stand for the character, and the entity's own body takes part in nothing (hasFallen).
 */
struct Ragdoll {
    static constexpr int BONE_LAYER = 1 << 1;  ///< A collision layer bit. Neither the owner's collider nor other bones collide with it.

    bool     active = false;
    EntityId root{};

    float                    rigScale = 1.0f;
    std::vector<RagdollBone> bones;

    bool held = false;  ///< Whether the animation held the bones in the last tick. Not saved.

    glm::mat4 pinnedWorld = glm::mat4(1.0f);  ///< Where `root` was in the world when the ragdoll became active. It stays there, so that moving this entity does not move the bones. Not saved.
    Transform rootRest;                       ///< The Transform of `root` before that, put back when the ragdoll stops.
    bool      pinned      = false;            ///< Whether `root` is held at pinnedWorld.
};

/**
 * @brief Destroy the bodies of a ragdoll and the node that groups them.
 *
 * The Ragdoll component stays.
 *
 * @param scene   The scene that holds them.
 * @param ragdoll The ragdoll. Its own entity is not changed.
 */
void destroyRagdollBodies(Scene& scene, const Ragdoll& ragdoll);

/**
 * @brief The rig that an entity's ragdoll stands for: its nearest Animator, as an import can put that below the entity.
 *
 * Any other rig below it, such as a bow in its hand, is no part of the ragdoll.
 *
 * @param scene The scene that holds the entity.
 * @param owner The entity with the Ragdoll, or one that is to get it.
 * @return The entity with the Animator, or null when there is none at or below @p owner.
 */
EntityId ragdollRig(const Scene& scene, EntityId owner);

/**
 * @brief Whether an entity is a bone of a ragdoll that the animation places.
 *
 * markPosedByAnimation() answers for many at once.
 *
 * @param scene  The scene that holds the ragdolls.
 * @param entity The entity. A dead one gives false.
 * @return True when it is alive and the ragdoll is not active.
 */
bool isPosedByAnimation(const Scene& scene, EntityId entity);

/**
 * @brief Whether the bones of an entity's own ragdoll fall in its place.
 *
 * Its own body then stays where it is and touches nothing, no query finds it, and its controller stops.
 */
bool hasFallen(const Scene& scene, EntityId entity);

/**
 * @brief Find every entity for which isPosedByAnimation() is true.
 *
 * @param scene  The scene that holds the ragdolls.
 * @param bySlot Receives true at the slot of each. A slot past its end is not one.
 */
void markPosedByAnimation(const Scene& scene, std::vector<bool>& bySlot);

/**
 * @brief Find every entity whose body the physics neither moves nor lets touch anything, for which isPosedByAnimation() or hasFallen() is true.
 *
 * @param scene  The scene that holds the ragdolls.
 * @param bySlot As above.
 */
void markInactive(const Scene& scene, std::vector<bool>& bySlot);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::RagdollBone)
    VKM_F(bone, "The rig's bone it is, by index")
    VKM_F(body, "The entity simulating it")
    VKM_F(bodyFromBone, "The bone as its body sees it: bone space to body space")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::Ragdoll)
    VKM_F(active, "On, physics poses the rig; off, the bodies follow the animation")
    VKM_F(root, "The node its bones' bodies are grouped under")
    VKM_F(rigScale, "The rig's world scale when its bones were built")
    VKM_F(bones, "One per simulated bone")
VKM_REFLECT_END()
