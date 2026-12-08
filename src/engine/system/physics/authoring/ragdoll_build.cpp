#define VKM_LOG_CATEGORY "PHYSICS"

#include "system/physics/authoring/ragdoll_build.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

#include "vkm_log/logger.h"

#include "vkm_physics/joint.h"

#include "base/math/rotation.h"
#include "ecs/scene.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/physics_settings.h"
#include "system/physics/authoring/collider_fit.h"

namespace Vkm::Engine {

namespace {

// The head includes the neck.
enum class Segment : uint8_t {
    Head,
    UpperTrunk,
    MiddleTrunk,
    LowerTrunk,
    UpperArm,
    Forearm,
    Hand,
    Thigh,
    Shank,
    Foot,
    Count,
};

constexpr float SEGMENT_PERCENT[] = {
    6.94f, 15.96f, 16.33f, 11.17f, 2.71f, 1.62f, 0.61f, 14.16f, 4.33f, 1.37f,
};  ///< In percent of the body's mass, in the order of Segment, an arm or a leg for one side. Source: de Leva, P. (1996), "Adjustments to Zatsiorsky-Seluyanov's segment inertia parameters", Journal of Biomechanics 29(9), 1223-1230, table 4, male.
static_assert(std::size(SEGMENT_PERCENT) == static_cast<size_t>(Segment::Count), "a share for every segment");

struct SegmentName {
    std::string_view part;  ///< Looked for in a bone's name, in lower case.
    Segment          segment;
};

constexpr SegmentName SEGMENT_NAMES[] = {
    {"forearm", Segment::Forearm},
    {"lowerarm", Segment::Forearm},
    {"lower_arm", Segment::Forearm},
    {"upperarm", Segment::UpperArm},
    {"upper_arm", Segment::UpperArm},
    {"hand", Segment::Hand},
    {"arm", Segment::UpperArm},
    {"shoulder", Segment::UpperTrunk},
    {"clavicle", Segment::UpperTrunk},
    {"upleg", Segment::Thigh},
    {"upperleg", Segment::Thigh},
    {"upper_leg", Segment::Thigh},
    {"thigh", Segment::Thigh},
    {"lowerleg", Segment::Shank},
    {"lower_leg", Segment::Shank},
    {"calf", Segment::Shank},
    {"shin", Segment::Shank},
    {"leg", Segment::Shank},
    {"foot", Segment::Foot},
    {"neck", Segment::Head},
    {"head", Segment::Head},
    {"chest", Segment::UpperTrunk},
    {"spine", Segment::MiddleTrunk},
    {"hip", Segment::LowerTrunk},
    {"pelvis", Segment::LowerTrunk},
};  ///< The first one found in a bone's name counts, so "forearm" and "upleg" come before "arm" and "leg".

constexpr std::string_view ARMATURE = "armature";

std::optional<Segment> namedSegment(const std::string& boneName) {
    std::string name(unqualifiedBoneName(boneName));
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // Blender's name for the root of a rig contains "arm".
    if (const size_t at = name.find(ARMATURE); at != std::string::npos) name.erase(at, ARMATURE.size());
    for (const SegmentName& named : SEGMENT_NAMES) {
        if (name.find(named.part) != std::string::npos) return named.segment;
    }
    return std::nullopt;
}

std::vector<Segment> segmentsOf(const SkeletonAsset& rig) {
    const size_t count = rig.bones.size();
    std::vector<std::optional<Segment>> named(count);
    for (size_t i = 0; i < count; ++i) named[i] = namedSegment(rig.bones[i].name);
    for (size_t i = 0; i < count; ++i) {
        const int32_t parent = rig.bones[i].parent;
        if (named[i] == Segment::Head && parent >= 0 && named[parent] == Segment::MiddleTrunk) {
            named[parent] = Segment::UpperTrunk;
        }
    }

    std::vector<Segment> segment(count, Segment::LowerTrunk);
    for (size_t i = 0; i < count; ++i) {
        const int32_t parent = rig.bones[i].parent;
        segment[i] = named[i] ? *named[i] : parent >= 0 ? segment[parent] : Segment::LowerTrunk;
    }
    return segment;
}

std::vector<glm::mat4> bindModel(const SkeletonAsset& rig) {
    std::vector<glm::mat4> model(rig.bones.size(), glm::mat4(1.0f));
    for (size_t i = 0; i < rig.bones.size(); ++i) {
        const glm::mat4 local = i < rig.bindPose.size()
            ? Transform::computeModelMatrix(Transform::fromPose(rig.bindPose[i]))
            : glm::mat4(1.0f);
        const int32_t parent = rig.bones[i].parent;
        model[i] = parent >= 0 ? model[parent] * local : local;
    }
    return model;
}

std::vector<int32_t> firstChildren(const SkeletonAsset& rig) {
    std::vector<int32_t> child(rig.bones.size(), -1);
    for (size_t i = 0; i < rig.bones.size(); ++i) {
        const int32_t parent = rig.bones[i].parent;
        if (parent < 0 || child[parent] >= 0) continue;
        child[parent] = static_cast<int32_t>(i);
    }
    return child;
}

struct BoneBodies {
    const SkeletonAsset&   rig;          ///< The world matrix of the space that the rig's bones are in.
    glm::mat4              model{1.0f};  ///< Of each bone, in model space (bindModel).
    std::vector<glm::mat4> bind;         ///< Null for a bone without a body.
    std::vector<EntityId>  bodyOf;       ///< Of each bone's body.
    std::vector<float>     volumes;      ///< The volume of each bone's body, by which the mass of a segment is shared among its bones.
};

// The capsule's round ends add to its length, so the straight part is shorter than the bone.
ColliderPart limbCapsule(float length, float thickness) {
    ColliderPart part;
    part.shape      = ColliderShape::Capsule;
    part.radius     = glm::max(length * thickness, Physics::MIN_SIZE);
    part.halfHeight = glm::max(length * 0.5f - part.radius, 0.0f);
    return part;
}

float volumeOf(const ColliderPart& capsule) {
    const float r2 = capsule.radius * capsule.radius;
    return glm::pi<float>() * r2 * (2.0f * capsule.halfHeight)
        + (4.0f / 3.0f) * glm::pi<float>() * r2 * capsule.radius;
}

RagdollBone addLimb(Scene& scene, BoneBodies& bones, size_t i, int32_t tailBone, float thickness) {
    const glm::vec3 head  = glm::vec3(bones.model * bones.bind[i][3]);
    const glm::vec3 tail  = glm::vec3(bones.model * bones.bind[tailBone][3]);
    const glm::vec3 along = tail - head;
    const float length    = glm::length(along);

    const ColliderPart capsule = limbCapsule(length, thickness);
    const EntityId body = scene.createEntity();
    scene.add(body, makeName(unqualifiedBoneName(bones.rig.bones[i].name)));

    // A capsule points along its own +Y.
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::quat aim    = glm::rotation(up, length > 0.0f ? along / length : up);
    const glm::vec3 center = (head + tail) * 0.5f;

    Transform transform;
    transform.position = center;
    transform.rotation = aim;
    scene.add(body, std::move(transform));

    Collider collider;
    collider.parts = { capsule };
    scene.add(body, std::move(collider));

    bones.bodyOf[i]  = body;
    bones.volumes[i] = volumeOf(capsule);

    RagdollBone limb;
    limb.bone = static_cast<int32_t>(i);
    limb.body = body;
    // The body is centered on the limb, and the bone is at the limb's start.
    const glm::mat4 bodyModel = glm::translate(glm::mat4(1.0f), center) * glm::mat4_cast(aim);
    limb.bodyFromBone = glm::inverse(bodyModel) * (bones.model * bones.bind[i]);
    return limb;
}

// The root gets one anyway when any other bone has one.
void shapeLimbs(Scene& scene, BoneBodies& bones, float thickness, Ragdoll& ragdoll) {
    const std::vector<int32_t> child = firstChildren(bones.rig);
    const auto fits = [&](size_t i) {
        const glm::vec3 head = glm::vec3(bones.bind[i][3]);
        const glm::vec3 tail = glm::vec3(bones.bind[child[i]][3]);
        const float length   = glm::length(glm::vec3(bones.model * glm::vec4(tail - head, 0.0f)));
        return length * thickness >= Physics::MIN_SIZE;
    };
    bool any = false;
    for (size_t i = 0; i < bones.rig.bones.size() && !any; ++i) any = child[i] >= 0 && fits(i);
    for (size_t i = 0; any && i < bones.rig.bones.size(); ++i) {
        if (child[i] < 0 || (bones.rig.bones[i].parent >= 0 && !fits(i))) continue;
        ragdoll.bones.push_back(addLimb(scene, bones, i, child[i], thickness));
    }
}

int32_t bodiedAncestor(const BoneBodies& bones, int32_t bone) {
    int32_t ancestor = bones.rig.bones[bone].parent;
    while (ancestor >= 0 && !bones.bodyOf[ancestor]) ancestor = bones.rig.bones[ancestor].parent;
    return ancestor;
}

bool axial(Segment segment) {
    return segment <= Segment::LowerTrunk;
}

bool hasSegment(const std::vector<Segment>& segment, Segment wanted) {
    return std::find(segment.begin(), segment.end(), wanted) != segment.end();
}

// A root with an unknown name counts as the pelvis.
const char* unplaced(const std::vector<Segment>& segment) {
    if (!hasSegment(segment, Segment::Head)) return "head";
    const bool trunk = hasSegment(segment, Segment::UpperTrunk) || hasSegment(segment, Segment::MiddleTrunk)
        || hasSegment(segment, Segment::LowerTrunk);
    if (!trunk) return "trunk";
    if (!hasSegment(segment, Segment::UpperArm) && !hasSegment(segment, Segment::Forearm)) return "arms";
    if (!hasSegment(segment, Segment::Thigh) && !hasSegment(segment, Segment::Shank)) return "legs";
    return nullptr;
}

std::array<float, static_cast<size_t>(Segment::Count)> segmentPercents(const std::vector<Segment>& segment) {
    std::array<float, static_cast<size_t>(Segment::Count)> percent;
    std::copy(std::begin(SEGMENT_PERCENT), std::end(SEGMENT_PERCENT), percent.begin());
    float present = 0.0f;
    float absent  = 0.0f;
    for (const Segment part : {Segment::UpperTrunk, Segment::MiddleTrunk, Segment::LowerTrunk}) {
        (hasSegment(segment, part) ? present : absent) += percent[static_cast<size_t>(part)];
    }
    for (const Segment part : {Segment::UpperTrunk, Segment::MiddleTrunk, Segment::LowerTrunk}) {
        float& own = percent[static_cast<size_t>(part)];
        own = hasSegment(segment, part) ? own + absent * own / present : 0.0f;
    }
    return percent;
}

std::vector<float> segmentShares(const BoneBodies& bones, const std::vector<Segment>& segment) {
    const size_t count = bones.rig.bones.size();
    const std::array<float, static_cast<size_t>(Segment::Count)> percents = segmentPercents(segment);

    std::vector<int32_t> runOf(count, -1);
    std::vector<int32_t> runTop;
    std::vector<float>   runVolume;
    std::array<int32_t, static_cast<size_t>(Segment::Count)> axialRun;
    axialRun.fill(-1);
    for (size_t i = 0; i < count; ++i) {
        const int32_t parent = bones.rig.bones[i].parent;
        int32_t& once = axialRun[static_cast<size_t>(segment[i])];
        if (axial(segment[i]) && once >= 0) {
            runOf[i] = once;
        } else if (!axial(segment[i]) && parent >= 0 && segment[parent] == segment[i]) {
            runOf[i] = runOf[parent];
        } else {
            runOf[i] = static_cast<int32_t>(runTop.size());
            runTop.push_back(static_cast<int32_t>(i));
            runVolume.push_back(0.0f);
            if (axial(segment[i])) once = runOf[i];
        }
        if (bones.bodyOf[i]) runVolume[runOf[i]] += bones.volumes[i];
    }

    std::vector<float> share(count, 0.0f);
    for (size_t i = 0; i < count; ++i) {
        if (bones.bodyOf[i]) {
            const float percent = percents[static_cast<size_t>(segment[i])];
            share[i] += percent * bones.volumes[i] / runVolume[runOf[i]];
        }
    }
    for (size_t run = 0; run < runTop.size(); ++run) {
        if (runVolume[run] > 0.0f) continue;
        const int32_t carrier = bodiedAncestor(bones, runTop[run]);
        if (carrier >= 0) share[carrier] += percents[static_cast<size_t>(segment[runTop[run]])];
    }
    return share;
}

// No body is lighter than 1 / Physics::MAX_JOINT_LOAD of one it is jointed to.
std::vector<float> volumeShares(const BoneBodies& bones) {
    std::vector<float> share = bones.volumes;
    const size_t count = share.size();
    // Raising one body may leave its neighbor too light, so this repeats, at most once for each bone.
    for (size_t pass = 0; pass < count; ++pass) {
        bool lifted = false;
        for (size_t i = 0; i < count; ++i) {
            if (!bones.bodyOf[i]) continue;
            const int32_t up = bodiedAncestor(bones, static_cast<int32_t>(i));
            if (up < 0) continue;
            float& self   = share[i];
            float& parent = share[up];
            const float least = std::max(self, parent) / Physics::MAX_JOINT_LOAD;
            if (self < least || parent < least) lifted = true;
            self   = std::max(self, least);
            parent = std::max(parent, least);
        }
        if (!lifted) break;
    }
    return share;
}

// A person whose bone names say too little is weighed by volume, which is logged.
void weighLimbs(
    Scene& scene,
    const BoneBodies& bones,
    const RagdollSettings& settings,
    const Ragdoll& ragdoll
) {
    const bool person = settings.weighing == RagdollWeighing::Person;
    const std::vector<Segment> segment = person ? segmentsOf(bones.rig) : std::vector<Segment>{};
    const char* missing = person ? unplaced(segment) : nullptr;
    if (missing) {
        LOG_WARNING(
            "buildRagdoll: '%s' is weighed as a person, but no bone of it is named as the common humanoid "
            "rigs name the %s, so its bones are weighed by their volumes; a rig no person's says so "
            "(RagdollSettings::weighing)",
            bones.rig.name().c_str(),
            missing
        );
    }
    const std::vector<float> share = person && !missing ? segmentShares(bones, segment) : volumeShares(bones);
    float total = 0.0f;
    for (const RagdollBone& limb : ragdoll.bones) total += share[limb.bone];

    for (const RagdollBone& limb : ragdoll.bones) {
        Rigidbody body;
        body.mass     = settings.mass * share[limb.bone] / total;
        body.canSleep = true;
        body.layer    = Ragdoll::BONE_LAYER;
        body.collidesWith &= ~Ragdoll::BONE_LAYER;
        scene.add(limb.body, std::move(body));
    }
}

struct Carried {
    std::vector<float>     mass;
    std::vector<glm::vec3> moment;  ///< The sum of each body's mass times its position.
};

Carried carriedBeyond(const Scene& scene, const BoneBodies& bones, const Ragdoll& ragdoll) {
    const size_t count = bones.rig.bones.size();
    Carried carried{std::vector<float>(count, 0.0f), std::vector<glm::vec3>(count, glm::vec3(0.0f))};
    for (const RagdollBone& limb : ragdoll.bones) {
        const float mass   = scene.get<Rigidbody>(limb.body).mass;
        const glm::vec3 at = scene.get<Transform>(limb.body).position;
        for (int32_t bone = limb.bone; bone >= 0; bone = bodiedAncestor(bones, bone)) {
            carried.mass[bone]   += mass;
            carried.moment[bone] += mass * at;
        }
    }
    return carried;
}

void jointLimbs(Scene& scene, const BoneBodies& bones, float muscle, const Ragdoll& ragdoll) {
    const Carried carried = carriedBeyond(scene, bones, ragdoll);
    const float gravity   = glm::length(scene.physics().gravity);

    for (const RagdollBone& limb : ragdoll.bones) {
        const int32_t ancestor = bodiedAncestor(bones, limb.bone);
        if (ancestor < 0) continue;

        const glm::vec3 pivot = glm::vec3(bones.model * bones.bind[limb.bone][3]);
        const Transform& self = scene.get<Transform>(limb.body);
        const Transform& up   = scene.get<Transform>(bones.bodyOf[ancestor]);

        Joint joint;
        joint.type            = Physics::JointType::Point;
        joint.connected       = bones.bodyOf[ancestor];
        joint.anchor          = glm::conjugate(self.rotation) * (pivot - self.position);
        joint.connectedAnchor = glm::conjugate(up.rotation) * (pivot - up.position);

        const float mass = carried.mass[limb.bone];
        const glm::vec3 center = carried.moment[limb.bone] / mass;
        joint.holdTorque = muscle * mass * gravity * glm::length(center - pivot);
        scene.add(limb.body, std::move(joint));
    }
}

void groupLimbs(Scene& scene, EntityId rigEntity, Ragdoll& ragdoll) {
    const EntityId root = scene.createEntity();
    scene.add(root, makeName("Ragdoll"));
    scene.add(root, Transform{});
    HierarchyOperations::setParent(scene, root, rigEntity);
    ragdoll.root = root;

    const glm::mat4 toParent = glm::inverse(HierarchyOperations::computeWorldMatrix(scene, root));
    for (const RagdollBone& limb : ragdoll.bones) {
        Transform& transform = scene.get<Transform>(limb.body);
        const glm::mat4 world =
            glm::translate(glm::mat4(1.0f), transform.position)
            * glm::mat4_cast(transform.rotation);
        const glm::mat4 local = toParent * world;

        transform.position = glm::vec3(local[3]);
        transform.rotation = Math::worldRotationOf(local);
        HierarchyOperations::setParent(scene, limb.body, root);
    }
}

} // namespace

void clearRagdoll(Scene& scene, EntityId rigEntity) {
    const Ragdoll* existing = scene.tryGet<Ragdoll>(rigEntity);
    if (!existing) return;

    destroyRagdollBodies(scene, *existing);

    // The owner collides with the bones' layer again.
    if (Rigidbody* owner = scene.tryGet<Rigidbody>(rigEntity)) {
        owner->collidesWith |= Ragdoll::BONE_LAYER;
    }
    scene.remove<Ragdoll>(rigEntity);
}

uint32_t buildRagdoll(
    Scene& scene,
    EntityId rigEntity,
    const SkeletonAsset& rig,
    const RagdollSettings& settings
) {
    if (rig.bones.empty()) return 0;

    const EntityId poseEntity  = HierarchyOperations::findInSelfOrDescendants<Animator>(scene, rigEntity);
    const EntityId frameEntity = poseEntity ? poseEntity : rigEntity;
    if (!scene.has<Transform>(frameEntity)) return 0;

    clearRagdoll(scene, rigEntity);

    // Placed in world space first. At the end the bodies go under one group entity.
    BoneBodies bones{
        rig,
        HierarchyOperations::computeWorldMatrix(scene, frameEntity),
        bindModel(rig),
        std::vector<EntityId>(rig.bones.size(), EntityId{}),
        std::vector<float>(rig.bones.size(), 0.0f)
    };
    Ragdoll ragdoll;
    // After all the bodies, because a body's share depends on the volumes of the others.
    shapeLimbs(scene, bones, settings.thickness, ragdoll);
    if (ragdoll.bones.empty()) {
        LOG_WARNING(
            "buildRagdoll: no bone of '%s' is long enough for a capsule %.2f of its length thick, and "
            "vkmPhysics takes none under %.3f m, so there is nothing to build; the previous ragdoll is "
            "cleared",
            rig.name().c_str(),
            static_cast<double>(settings.thickness),
            static_cast<double>(Physics::MIN_SIZE)
        );
        return 0;
    }
    weighLimbs(scene, bones, settings, ragdoll);
    jointLimbs(scene, bones, settings.muscle, ragdoll);

    if (Rigidbody* owner = scene.tryGet<Rigidbody>(rigEntity)) {
        owner->collidesWith &= ~Ragdoll::BONE_LAYER;
    }
    groupLimbs(scene, rigEntity, ragdoll);
    ragdoll.rigScale = glm::length(glm::vec3(bones.model[0]));

    const uint32_t count = static_cast<uint32_t>(ragdoll.bones.size());
    scene.add(rigEntity, std::move(ragdoll));
    return count;
}

} // namespace Vkm::Engine
