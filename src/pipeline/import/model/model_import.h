#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "ecs/entity.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;
struct SourceImage;
struct SourceModel;

/**
 * @brief The rig of a model file, and the node of its first bone.
 */
struct Rig {
    SkeletonAsset                          skeleton;
    int32_t                                rootNode = -1;
    std::unordered_map<uint32_t, uint16_t> boneOfNode;  ///< The index of the bone that each of the file's nodes is.
};

/**
 * @brief Build the rig of a model file, which all of its skinned meshes use.
 *
 * It has every joint that a mesh uses and the nodes that connect them, each bone after its parent.
 *
 * @param model The parsed file.
 * @param file  Its name, for the log.
 * @return The rig. Empty when the file has no bones, when they form more than one rig, or when the rig has a fault (findSkeletonFault). The last two are logged.
 */
Rig buildRig(const SourceModel& model, const std::string& file);

/**
 * @brief Build one mesh of a model file.
 *
 * A mesh without a skin also gets UVs for a lightmap.
 *
 * @param model The parsed file.
 * @param file  Its name, from which the names of the rig and of the material are made.
 * @param index The index of the mesh in the file.
 * @param rig   The rig from buildRig(). When it is empty, a skinned mesh is built without its skin.
 * @return The mesh; empty when the file has none with this index.
 */
MeshAsset buildMesh(const SourceModel& model, const std::string& file, int index, const Rig& rig);

/**
 * @brief The rig that a clip moves, and its name, which is stored in the clip.
 */
struct ClipRig {
    SkeletonAsset skeleton;
    std::string   name;  ///< Such as `mannequin.glb:skeleton`: that of the clip's own file, or the one in the file's settings.
};

/**
 * @brief Build one clip of a model file for @p rig.
 *
 * The bones are found by their names.
 *
 * A channel for a node that the rig does not have is dropped, and so is a marker that has no name or is outside the clip's time. Their number is logged.
 *
 * @param model   The parsed file.
 * @param file    Its name, for the log.
 * @param index   The index of the clip in the file.
 * @param rig     The rig that the clip moves.
 * @param markers The markers for the clip (ImportSettings::Clip).
 * @return The clip. Empty when the file has none with this index, or when no channel fits a bone of @p rig.
 */
AnimationClipAsset buildClip(
    const SourceModel& model,
    const std::string& file,
    int index,
    const ClipRig& rig,
    std::vector<ClipMarker> markers
);

/**
 * @brief Describe one material of a model file in the JSON form of a `.material` file (materialToJson): its values, and its maps by the names of their images.
 *
 * @param model The parsed file.
 * @param file  Its name.
 * @param index The index of the material in the file.
 * @return The JSON; null when the file has no material with this index.
 */
nlohmann::json materialDocument(const SourceModel& model, const std::string& file, int index);

/**
 * @brief The name under which an image of a model file is read: `<file>:imgN` for one inside the file, or else the path of its own file.
 *
 * @param image One of the model's images.
 * @param file  The model file's name.
 * @return The name; empty for an image that should be inside the file but could not be read.
 */
std::string imageName(const SourceImage& image, const std::string& file);

/**
 * @brief The result of an import.
 */
struct ModelImport {
    EntityId root{};         ///< Empty when no entity was created, which is no error for a file with only animations.
    uint32_t clips = 0;      ///< How many animation clips were imported.
    bool     ok    = false;  ///< Whether the file could be read and used.
};

/**
 * @brief Import a whole model file of the project into @p scene, with one root entity.
 *
 * Each node that is more than a bone gets an entity. A node with one mesh that is not skinned has the mesh on its own entity, and all other meshes get entities below it.
 *
 * A file with a rig gets one Animator, on the entity in whose space the bones are: the parent of the first bone, or else the root.
 *
 * An animation of a file without a mesh moves the rig that the file's `.import` names. When it names none, that is the one loaded rig with the bones that the file moves, which is then written there.
 *
 * @param path The model file, in the project.
 * @param resources Receives the assets.
 * @param scene The scene to create the entities in.
 * @return What was imported.
 */
ModelImport importModelIntoScene(const std::string& path, ResourceManager& resources, Scene& scene);

} // namespace Vkm::Engine
