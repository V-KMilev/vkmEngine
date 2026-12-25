#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "resource/asset/bone_pose.h"
#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief One joint of a rig.
 *
 * Files and code refer to it by its name (SkeletonAsset::indexOf), as its index can change when the rig is imported again.
 */
struct Bone {
    std::string name;
    int32_t     parent = -1;  ///< The parent's index, always below this bone's own; -1 for a root.
};

/**
 * @brief A rig: an array of bones with each parent before its children, and the bind pose.
 *
 * The three arrays have the same length.
 */
struct SkeletonAsset : public Resource {
    static constexpr uint32_t MAX_BONES = 1u << 16;  ///< What a vertex can name in the 16 bits of SkinVertex::bones.

    std::vector<Bone>      bones;
    std::vector<glm::mat4> inverseBind;  ///< From the rig's model space to the bone's own space, in the bind pose.

    std::vector<BonePose>  bindPose;  ///< Each bone's pose relative to its parent, used where a clip has no keys for the bone. It cannot be worked out exactly from `inverseBind` once a bone has a scale.

    /**
     * @brief The index of a bone.
     *
     * It searches every bone, so look a bone up once and keep the index.
     *
     * @param name The bone's name.
     * @return The index in `bones`, or -1 when the rig has no such bone.
     */
    int32_t indexOf(std::string_view name) const;
};

/**
 * @brief A bone's name without the namespace, which is everything up to the last colon: "rig:Hips" becomes "Hips".
 *
 * @param name The bone's name as the rig has it. One that ends in a colon is returned whole.
 * @return The part after the namespace, as a view into @p name.
 */
std::string_view unqualifiedBoneName(std::string_view name);

/**
 * @brief Find why a rig cannot be posed: its three arrays differ in length, a parent does not come before its children, or it has more than MAX_BONES bones.
 *
 * @param skeleton The rig to check.
 * @return The first fault found, worded to follow "cannot be posed - ", or an empty string when there is none.
 */
std::string findSkeletonFault(const SkeletonAsset& skeleton);

using SkeletonHandle = Handle<SkeletonAsset>;

} // namespace Vkm::Engine
