#pragma once

#include <glm/glm.hpp>

#include "ecs/component/scene/transform.h"

namespace Vkm::Engine {

struct BoneSocket;
class PoseBuffer;
class ResourceManager;
class Scene;

/**
 * @brief Where an entity with a BoneSocket stands on its bone.
 *
 * @param socket The entity's socket.
 * @param bone   The bone's pose in the rig's space, from PoseBuffer::global().
 * @return The entity's local Transform, as the rig is its parent.
 */
Transform placeOnBone(const BoneSocket& socket, const glm::mat4& bone);

/**
 * @brief Pose a scene as it stands before Play: each rig in its clip's pose at the Animator's time, and each entity with a BoneSocket on its bone.
 *
 * It is for a scene that no system runs on, such as a prefab built for its picture. What SkeletalAnimationSystem and BoneSocketSystem would report stays where it is, and is not logged. A ragdoll's rig stands in its clip's pose too.
 *
 * @param scene     The Transform of each socketed entity is written.
 * @param resources Holds the skeletons and the clips.
 * @param poses     Cleared first. Gets a slice for each rig that can be posed.
 */
void poseAtRest(Scene& scene, const ResourceManager& resources, PoseBuffer& poses);

} // namespace Vkm::Engine
