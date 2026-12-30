#pragma once

#include <vector>

#include <glm/glm.hpp>

#include "resource/asset/skeleton_asset.h"
#include "core/frame/pose_buffer.h"

namespace Vkm::Engine {

class Scene;
struct Ragdoll;

/**
 * @brief The world pose of one ragdoll bone's body.
 */
struct RagdollBodyPose {
    glm::mat4 world     = glm::mat4(1.0f);  ///< Without a scale, as the physics has it.
    bool      simulated = false;            ///< False when there is no body. The bone then follows its parent.
};

/**
 * @brief Read the world pose of every bone's body, for one ragdoll.
 *
 * For an active ragdoll with a pinned root, the poses are relative to where the root was pinned, not to where it is now.
 *
 * @param scene   Holds the bodies.
 * @param ragdoll Says which body each bone has.
 * @param out     Gets one pose for each bone of the ragdoll, in order, after what it holds.
 */
void gatherRagdollBodies(const Scene& scene, const Ragdoll& ragdoll, std::vector<RagdollBodyPose>& out);

/**
 * @brief Write a rig's pose from the bodies of its ragdoll.
 *
 * A bone without a body follows its parent in the bind pose.
 *
 * @param ragdoll  Says which body each bone has.
 * @param bodies   One pose for each bone of the ragdoll, from gatherRagdollBodies().
 * @param skeleton Must pass findSkeletonFault(), which is not checked here.
 * @param toRig    The way from the world into the space of the rig's entity, from HierarchyOperations::bodySpaceOf().
 * @param out      Has room for every bone of the skeleton.
 */
void composeRagdollPose(
    const Ragdoll& ragdoll,
    const RagdollBodyPose* bodies,
    const SkeletonAsset& skeleton,
    const glm::mat4& toRig,
    const PoseWrite& out
);

} // namespace Vkm::Engine
