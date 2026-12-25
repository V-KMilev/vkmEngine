#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

struct SkeletonAsset;

/**
 * @brief Where one channel of one bone keeps its keys: a range in the clip's flat arrays.
 */
struct ClipChannel {
    uint32_t first = 0;
    uint32_t count = 0;  ///< 0 means the clip does not move this channel, and the bind pose is used.
};

/**
 * @brief The position, rotation and scale keys of one bone.
 */
struct ClipBone {
    ClipChannel position;
    ClipChannel rotation;
    ClipChannel scale;
};

/**
 * @brief A named moment in a clip, which the clip announces when playback reaches it.
 *
 * Two markers may share a name, and code cannot tell them apart.
 */
struct ClipMarker {
    std::string name;
    float       time = 0.0f;  ///< Seconds from the start of the clip, from 0 to its duration.
};

/**
 * @brief A cooked animation: the keys of every bone, in six flat arrays.
 */
struct AnimationClipAsset : public Resource {
    std::string skeleton;         ///< The name of the rig whose bones `bones` follows.

    float duration = 0.0f;  ///< In seconds. The clip may go on after its last key.

    std::vector<ClipBone> bones;  ///< One entry for each bone of the skeleton, in its order.

    std::vector<ClipMarker> markers;  ///< In time order.

    std::vector<float>     positionTimes;
    std::vector<glm::vec3> positions;
    std::vector<float>     rotationTimes;
    std::vector<glm::quat> rotations;
    std::vector<float>     scaleTimes;
    std::vector<glm::vec3> scales;
};

/**
 * @brief Find why a clip cannot be played.
 *
 * It does not check whether the clip fits a rig (clipFitsRig).
 *
 * @param clip The clip to check.
 * @return The first fault found, worded to follow "cannot be played - ", or an empty string when there is none.
 */
std::string findClipFault(const AnimationClipAsset& clip);

/**
 * @brief Whether a clip was cooked for a rig: it names that rig, and has an entry for each of its bones.
 *
 * On another rig it would move the wrong bones.
 *
 * @param clip     The clip.
 * @param skeleton The rig it would pose.
 * @return True when the clip fits the rig.
 */
bool clipFitsRig(const AnimationClipAsset& clip, const SkeletonAsset& skeleton);

using AnimationClipHandle = Handle<AnimationClipAsset>;

} // namespace Vkm::Engine
