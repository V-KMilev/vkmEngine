#define VKM_LOG_CATEGORY "IMPORT"

#include "import/model/model_import.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/profiler.h"
#include "cook/import_settings.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "import/model/source_model.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/json/reflect_json.h"
#include "io/project/roots.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

using JointBinds = std::unordered_map<uint32_t, glm::mat4>;  ///< The inverse bind matrix of each joint, by its node.

// A joint that two meshes share keeps the matrix of the first one.
JointBinds jointBinds(const SourceModel& model) {
    JointBinds binds;
    for (const SourceMesh& mesh : model.meshes) {
        for (const SourceBone& bone : mesh.bones) binds.emplace(bone.node, bone.inverseBind);
    }
    return binds;
}

struct RigSpan {
    uint32_t           root = 0;  ///< The deepest node that has every joint in its tree. It can be a joint itself.
    std::set<uint32_t> nodes;     ///< The root, the joints and every node between them.
};

RigSpan rigSpanOf(const SourceModel& model, const JointBinds& binds) {
    // Every node comes after its parent, so from the last one on, a node has all of its own before it counts for its parent.
    std::vector<size_t> joints(model.nodes.size(), 0);
    for (size_t i = model.nodes.size(); i-- > 0;) {
        joints[i] += binds.count(static_cast<uint32_t>(i));
        const int32_t parent = model.nodes[i].parent;
        if (parent >= 0) joints[static_cast<size_t>(parent)] += joints[i];
    }
    RigSpan span;
    for (uint32_t i = 0; i < joints.size(); ++i) {
        if (joints[i] == binds.size()) span.root = i;
    }
    for (uint32_t i = span.root; i < joints.size(); ++i) {
        if (joints[i] > 0) span.nodes.insert(i);
    }
    return span;
}

size_t rigCountOf(const SourceModel& model, const JointBinds& binds, const RigSpan& span) {
    if (binds.count(span.root) > 0) return 1;
    const std::vector<uint32_t>& children = model.nodes[span.root].children;
    const auto leadsToJoint = [&](uint32_t child) { return span.nodes.count(child) > 0; };
    return static_cast<size_t>(std::count_if(children.begin(), children.end(), leadsToJoint));
}

Rig rigOf(const SourceModel& model, const JointBinds& binds, const RigSpan& span) {
    Rig rig;
    SkeletonAsset& skeleton = rig.skeleton;
    std::vector<glm::mat4> globals;
    for (const uint32_t node : span.nodes) {
        const SourceNode& source = model.nodes[node];
        const int32_t parent     = node == span.root
            ? -1
            : rig.boneOfNode.at(static_cast<uint32_t>(source.parent));
        const glm::mat4 local = Transform::computeModelMatrix(source.local);
        globals.push_back(parent < 0 ? local : globals[static_cast<size_t>(parent)] * local);

        rig.boneOfNode[node] = static_cast<uint16_t>(skeleton.bones.size());
        skeleton.bones.push_back({source.name, parent});
        skeleton.bindPose.push_back(source.local.pose());
        // No vertex uses a node that only connects joints, so nothing reads its inverse bind matrix.
        const auto bind = binds.find(node);
        skeleton.inverseBind.push_back(bind != binds.end() ? bind->second : glm::inverse(globals.back()));
    }
    rig.rootNode = static_cast<int32_t>(span.root);
    return rig;
}

void warnBonesNamedAlike(const SkeletonAsset& skeleton, const std::string& file) {
    std::unordered_set<std::string> named;
    for (const Bone& bone : skeleton.bones) {
        if (named.insert(bone.name).second) continue;
        LOG_WARNING(
            "Model '%s': two bones are named '%s'; a clip moves only the first",
            file.c_str(),
            bone.name.c_str()
        );
    }
}

} // namespace

Rig buildRig(const SourceModel& model, const std::string& file) {
    const JointBinds binds = jointBinds(model);
    if (binds.empty()) return {};

    const RigSpan span = rigSpanOf(model, binds);
    if (const size_t rigs = rigCountOf(model, binds, span); rigs > 1) {
        LOG_ERROR(
            "Model '%s': its bones form %zu separate rigs under '%s'; a file has to hold one rig",
            file.c_str(),
            rigs,
            model.nodes[span.root].name.c_str()
        );
        return {};
    }

    Rig rig = rigOf(model, binds, span);
    const std::string fault = findSkeletonFault(rig.skeleton);
    if (!fault.empty()) {
        LOG_ERROR("Model '%s': its rig cannot be posed - %s", file.c_str(), fault.c_str());
        return {};
    }
    warnBonesNamedAlike(rig.skeleton, file);
    return rig;
}

namespace {

std::vector<ClipMarker> usableMarkers(
    std::vector<ClipMarker> markers,
    float duration,
    const std::string& clip
) {
    const auto unusable = [&](const ClipMarker& marker) {
        return marker.name.empty() || !std::isfinite(marker.time)
            || marker.time < 0.0f || marker.time > duration;
    };
    const auto keep    = std::remove_if(markers.begin(), markers.end(), unusable);
    const auto dropped = static_cast<size_t>(markers.end() - keep);
    if (dropped > 0) {
        LOG_WARNING(
            "Clip '%s': dropped %zu marker(s) with no name or a time outside its %.3f seconds",
            clip.c_str(),
            dropped,
            static_cast<double>(duration)
        );
        markers.erase(keep, markers.end());
    }
    std::stable_sort(
        markers.begin(),
        markers.end(),
        [](const ClipMarker& a, const ClipMarker& b) { return a.time < b.time; }
    );
    return markers;
}

template<typename T>
ClipChannel addKeys(
    std::vector<float>& clipTimes,
    std::vector<T>& clipValues,
    const std::vector<float>& times,
    const std::vector<T>& values
) {
    const ClipChannel channel{static_cast<uint32_t>(clipValues.size()), static_cast<uint32_t>(values.size())};
    clipTimes.insert(clipTimes.end(), times.begin(), times.end());
    clipValues.insert(clipValues.end(), values.begin(), values.end());
    return channel;
}

void bindSkin(MeshAsset& mesh, const SourceMesh& source, const std::string& file, const Rig& rig) {
    std::vector<uint16_t> toRig;
    toRig.reserve(source.bones.size());
    // The rig has every joint of every mesh. Two joints can have the same name, so each one is looked up by its node.
    for (const SourceBone& bone : source.bones) toRig.push_back(rig.boneOfNode.at(bone.node));

    mesh.skin = source.geometry.skin;
    for (SkinVertex& skin : mesh.skin) {
        if (skin.weights[0] == 0) {
            // With only zero weights the vertex would end up at the origin. Bound to the root, it stays in its place.
            skin            = SkinVertex{};
            skin.weights[0] = 255;
            continue;
        }
        for (int k = 0; k < 4; ++k) skin.bones[k] = skin.weights[k] ? toRig[skin.bones[k]] : uint16_t{0};
    }
    mesh.skeleton = AssetName::skeleton(file);
    mesh.computeAndSetSkinRadius(rig.skeleton);
}

} // namespace

AnimationClipAsset buildClip(
    const SourceModel& model,
    const std::string& file,
    int index,
    const ClipRig& rig,
    std::vector<ClipMarker> markers
) {
    AnimationClipAsset out;
    if (index < 0 || index >= static_cast<int>(model.clips.size())) return out;
    const SourceClip& source = model.clips[static_cast<size_t>(index)];
    if (rig.skeleton.bones.empty()) return out;

    out.skeleton = rig.name;
    out.duration = std::max(0.0f, source.duration);
    out.bones.resize(rig.skeleton.bones.size());

    unsigned dropped = 0;
    for (const SourceChannel& channel : source.channels) {
        const int32_t bone = rig.skeleton.indexOf(model.nodes[channel.node].name);
        // The node is not in the rig, as for a camera or an object beside the character.
        if (bone < 0) {
            ++dropped;
            continue;
        }
        ClipBone& target = out.bones[static_cast<size_t>(bone)];
        target.position = addKeys(out.positionTimes, out.positions, channel.positionTimes, channel.positions);
        target.rotation = addKeys(out.rotationTimes, out.rotations, channel.rotationTimes, channel.rotations);
        target.scale    = addKeys(out.scaleTimes, out.scales, channel.scaleTimes, channel.scales);
    }
    if (out.positions.empty() && out.rotations.empty() && out.scales.empty()) {
        LOG_ERROR(
            "Clip '%s': none of its %zu channels name a bone of rig '%s'; it animates a different rig",
            AssetName::clip(file, index).c_str(),
            source.channels.size(),
            rig.name.c_str()
        );
        return {};
    }
    if (dropped) {
        LOG_WARNING(
            "Clip '%s': dropped %u channel(s) naming nodes outside the rig",
            AssetName::clip(file, index).c_str(),
            dropped
        );
    }
    out.markers = usableMarkers(std::move(markers), out.duration, AssetName::clip(file, index));
    return out;
}

MeshAsset buildMesh(const SourceModel& model, const std::string& file, int index, const Rig& rig) {
    MeshAsset out;
    if (index < 0 || index >= static_cast<int>(model.meshes.size())) return out;
    const SourceMesh& source = model.meshes[static_cast<size_t>(index)];
    if (source.geometry.vertices.empty()) return out;

    out.vertices = source.geometry.vertices;
    out.indices  = source.geometry.indices;
    // A part without a material uses the one that the reader made up, which is not in the file.
    if (source.material < model.materials.size() && static_cast<int32_t>(source.material) != model.standIn) {
        out.material = AssetName::material(file, static_cast<int>(source.material));
    }
    if (!source.bones.empty() && !source.geometry.skin.empty() && !rig.skeleton.bones.empty()) {
        bindSkin(out, source, file, rig);
    }

    out.computeAndSetBounds();
    return out;
}

std::string imageName(const SourceImage& image, const std::string& file) {
    if (image.ref.empty()) return {};
    if (image.ref.front() == '*') {
        // It should be inside the file, but could not be decoded.
        if (image.embedded.empty()) return {};
        return AssetName::image(file, std::stoi(image.ref.substr(1)));
    }
    // An image beside the model has its own path, from the same root as the model's.
    return (std::filesystem::path(file).parent_path() / image.ref).lexically_normal().generic_string();
}

nlohmann::json materialDocument(const SourceModel& model, const std::string& file, int index) {
    if (index < 0 || index >= static_cast<int>(model.materials.size())) return nullptr;
    const SourceMaterial& source = model.materials[static_cast<size_t>(index)];
    nlohmann::json document = ReflectJson::toJson(source.values);
    for (const SourceMap& map : source.maps) {
        const std::string named = imageName(model.images[map.image], file);
        if (named.empty()) continue;
        for (const TexField& field : MATERIAL_TEXTURE_FIELDS) {
            if (field.member == map.slot) document[MATERIAL_MAPS_KEY][field.key] = named;
        }
    }
    return document;
}

namespace {

// Only the loaded rigs that have a bone which the file's animations move.
std::vector<std::string> rigsFitting(const SourceModel& model, const ResourceManager& resources) {
    std::unordered_set<std::string> moved;
    for (const SourceClip& clip : model.clips) {
        for (const SourceChannel& channel : clip.channels) moved.insert(model.nodes[channel.node].name);
    }
    const auto isMoved = [&](const Bone& bone) { return moved.count(bone.name) > 0; };
    std::vector<std::string> rigs;
    resources.forEachOfType<SkeletonAsset>([&](SkeletonHandle, const SkeletonAsset& rig) {
        if (rig.isHidden() || std::none_of(rig.bones.begin(), rig.bones.end(), isMoved)) return;
        rigs.push_back(rig.name());
    });
    return rigs;
}

// A clip whose settings name a rig keeps it.
bool bindToLoadedRig(const SourceModel& model, const std::string& ref, const ResourceManager& resources) {
    const std::filesystem::path file = Roots::resolveProjectPath(ref);
    ImportSettings settings = ImportSettings::of(file);
    std::vector<std::string> unbound;
    for (size_t i = 0; i < model.clips.size(); ++i) {
        const std::string part = AssetName::partOf(AssetName::clip(ref, static_cast<int>(i)));
        if (settings.clips[part].rig.empty()) unbound.push_back(part);
    }
    if (unbound.empty()) return true;

    const std::vector<std::string> rigs = rigsFitting(model, resources);
    if (rigs.size() != 1) {
        LOG_ERROR(
            "'%s' holds %zu animation(s) and no rig of its own, and %zu of the loaded rigs have the bones they "
            "move, where it takes one: import the character first, or name the rig in its settings (%s)",
            ref.c_str(),
            model.clips.size(),
            rigs.size(),
            AssetName::settingsOf(ref).c_str()
        );
        return false;
    }
    for (const std::string& part : unbound) settings.clips[part].rig = rigs.front();
    if (!settings.writeFor(file)) return false;
    LOG_INFO("'%s': its animations are bound to the rig '%s'", ref.c_str(), rigs.front().c_str());
    return true;
}

ModelImport importClipsOnly(const SourceModel& model, const std::string& ref, ResourceManager& resources) {
    if (model.clips.empty()) {
        LOG_ERROR("Model import failed '%s': it holds no mesh and no animation", ref.c_str());
        return {};
    }
    if (!bindToLoadedRig(model, ref, resources)) return {};

    uint32_t imported = 0;
    for (size_t i = 0; i < model.clips.size(); ++i) {
        if (loadAsset<AnimationClipAsset>(AssetName::clip(ref, static_cast<int>(i)), resources)) ++imported;
    }
    if (imported == 0) return {};
    LOG_INFO(
        "Imported %u clip(s) from '%s'. Nothing was added to the scene: the file has no mesh.",
        imported,
        ref.c_str()
    );
    return {EntityId{}, imported, true};
}

struct RigAssets {
    SkeletonHandle      skeleton;
    AnimationClipHandle firstClip;
    uint32_t            clips = 0;  ///< Only those that loaded.
};

RigAssets loadRigAssets(
    const SourceModel& model,
    const std::string& ref,
    const Rig& rig,
    ResourceManager& resources
) {
    RigAssets added;
    if (rig.skeleton.bones.empty()) return added;

    added.skeleton = loadAsset<SkeletonAsset>(AssetName::skeleton(ref), resources);
    for (size_t i = 0; i < model.clips.size(); ++i) {
        const AnimationClipHandle handle =
            loadAsset<AnimationClipAsset>(AssetName::clip(ref, static_cast<int>(i)), resources);
        if (!handle) continue;
        ++added.clips;
        if (!added.firstClip) added.firstClip = handle;
    }
    return added;
}

// A bone that carries something, such as a tool in a hand, keeps its whole chain.
std::vector<bool> boneOnlyNodes(const SourceModel& model, const SkeletonAsset& skeleton) {
    std::unordered_set<std::string> boneNames;
    for (const Bone& bone : skeleton.bones) boneNames.insert(bone.name);

    // From the last one on, because every node comes after its parent.
    std::vector<bool> boneOnly(model.nodes.size(), false);
    for (size_t i = model.nodes.size(); i-- > 0;) {
        const SourceNode& node = model.nodes[i];
        boneOnly[i] = node.meshes.empty() && boneNames.count(node.name) > 0
            && std::all_of(node.children.begin(), node.children.end(), [&](uint32_t child) { return boneOnly[child]; });
    }
    return boneOnly;
}

std::string stemOf(const std::string& path) {
    return std::filesystem::path(path).stem().string();
}

struct SpawnedNodes {
    std::vector<EntityId> nodeEntity;     ///< Of each node of the file; empty for one that needs none. The first is the import's root.
    std::vector<EntityId> skinnedMeshes;  ///< Each is an entity of its own, which is then moved below the Animator.
};

SpawnedNodes spawnNodes(
    const SourceModel& model,
    const std::string& ref,
    const std::vector<bool>& boneOnly,
    ResourceManager& resources,
    Scene& scene
) {
    // A mesh without vertices has no asset.
    const auto meshFor = [&](uint32_t idx) -> MeshHandle {
        if (model.meshes[idx].geometry.vertices.empty()) return {};
        return loadAsset<MeshAsset>(AssetName::mesh(ref, static_cast<int>(idx)), resources);
    };
    const auto materialFor = [&](uint32_t idx) -> MaterialHandle {
        return loadAsset<MaterialAsset>(AssetName::material(ref, static_cast<int>(idx)), resources);
    };

    // The import's root stands for the root node of the file.
    const EntityId root = scene.createEntity();
    scene.add(root, model.nodes.front().local);
    scene.add(root, makeName(stemOf(ref)));
    SpawnedNodes spawned;
    spawned.nodeEntity.resize(model.nodes.size());
    spawned.nodeEntity.front() = root;

    for (size_t i = 1; i < model.nodes.size(); ++i) {
        if (boneOnly[i]) continue;
        const SourceNode& source = model.nodes[i];

        EntityId e = scene.createEntity();
        scene.add(e, source.local);
        scene.add(e, makeName(source.name.empty() ? "node" : source.name));
        HierarchyOperations::setParent(scene, e, spawned.nodeEntity[static_cast<size_t>(source.parent)]);
        spawned.nodeEntity[i] = e;

        for (const uint32_t mi : source.meshes) {
            MeshHandle mh = meshFor(mi);
            if (!mh) continue;
            MaterialHandle mat = materialFor(model.meshes[mi].material);
            // A skinned mesh gets an entity of its own, because it is moved below the Animator and the children of its node must stay.
            const bool skinned = !model.meshes[mi].bones.empty();
            if (source.meshes.size() == 1 && !skinned) {
                scene.add(e, Mesh{mh, mat});
            } else {
                EntityId sub = scene.createEntity();
                scene.add(sub, Transform{});
                scene.add(sub, makeName("mesh" + std::to_string(mi)));
                scene.add(sub, Mesh{mh, mat});
                HierarchyOperations::setParent(scene, sub, e);
                if (skinned) spawned.skinnedMeshes.push_back(sub);
            }
        }
    }
    return spawned;
}

void attachAnimator(
    Scene& scene,
    const SourceModel& model,
    const Rig& rig,
    const RigAssets& animation,
    const SpawnedNodes& spawned
) {
    // The Animator goes on the parent of the first bone, because the poses are in that parent's space.
    const auto& nodes = spawned.nodeEntity;
    const int32_t rigFrame = model.nodes[static_cast<size_t>(rig.rootNode)].parent;
    const EntityId framed    = rigFrame >= 0 ? nodes[static_cast<size_t>(rigFrame)] : EntityId{};
    const EntityId rigEntity = framed ? framed : nodes.front();
    Animator animator;
    animator.skeleton = animation.skeleton;
    animator.clip     = animation.firstClip;
    scene.add(rigEntity, animator);

    // The inverse bind matrices already bring skinned vertices into the space of the rig, so a transform of the entity would be applied twice.
    for (EntityId skinned : spawned.skinnedMeshes) {
        HierarchyOperations::setParent(scene, skinned, rigEntity);
        scene.get<Transform>(skinned) = Transform{};
    }
}

} // namespace

ModelImport importModelIntoScene(const std::string& path, ResourceManager& resources, Scene& scene) {
    PROFILE_SCOPE("ModelImport");
    const std::string ref = Roots::toProjectRelative(path);

    const std::shared_ptr<const SourceModel> model = loadSourceModel(
        Roots::resolveProjectPath(ref).string(),
        ref
    );
    if (!model) return {};
    if (model->meshes.empty()) return importClipsOnly(*model, ref, resources);

    const Rig rig = buildRig(*model, ref);
    const std::vector<bool> boneOnly = boneOnlyNodes(*model, rig.skeleton);
    const RigAssets animation = loadRigAssets(*model, ref, rig, resources);
    const SpawnedNodes spawned = spawnNodes(*model, ref, boneOnly, resources, scene);
    if (animation.skeleton) attachAnimator(scene, *model, rig, animation, spawned);

    LOG_INFO(
        "Imported model '%s' (%zu meshes, %zu materials, %zu bones, %u clips)",
        ref.c_str(),
        model->meshes.size(),
        model->materials.size(),
        rig.skeleton.bones.size(),
        animation.clips
    );
    return {spawned.nodeEntity.front(), animation.clips, true};
}

} // namespace Vkm::Engine
