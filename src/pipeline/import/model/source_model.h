#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/scene/transform.h"
#include "io/asset/asset_folder.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief One node in the hierarchy of a model file.
 */
struct SourceNode {
    std::string           name;         ///< Always UTF-8.
    int32_t               parent = -1;  ///< Its index in SourceModel::nodes, always lower than this node's.
    Transform             local;
    std::vector<uint32_t> meshes;       ///< Their indices in SourceModel::meshes.
    std::vector<uint32_t> children;     ///< Their indices in SourceModel::nodes, in the order of the file.
};

/**
 * @brief A joint that the skin of a mesh uses.
 */
struct SourceBone {
    uint32_t  node = 0;           ///< Its index in SourceModel::nodes.
    glm::mat4 inverseBind{1.0f};  ///< From the mesh's space to the joint's space, in the bind pose.
};

/**
 * @brief One part of a model file that is drawn with a single material.
 *
 * The bone indices in its skin are indices into `bones`, and a vertex with only zero weights has no bone.
 */
struct SourceMesh {
    MeshAsset               geometry;
    std::vector<SourceBone> bones;
    uint32_t                material = 0;  ///< Its index in SourceModel::materials.
};

/**
 * @brief An image that a material uses, inside the model file or in a file beside it.
 */
struct SourceImage {
    std::string                ref;       ///< "*<index>" for an image inside the file, or else its path as the model gives it, always UTF-8.
    std::vector<unsigned char> embedded;  ///< The content of the image file (PNG, JPEG, ...) when it is inside the model.

    bool sharp = false;  ///< Whether the model asks for its nearest texel, as for pixel art. Only the image's own settings give that.
};

/**
 * @brief One map of a material, with the image that it uses.
 */
struct SourceMap {
    MaterialMapMember slot  = nullptr;
    TextureUsage      usage = TextureUsage::Data;
    uint32_t          image = 0;  ///< Its index in SourceModel::images.
};

/**
 * @brief A material as the file describes it.
 *
 * Its maps are not loaded.
 */
struct SourceMaterial {
    MaterialAsset          values;  ///< No texture is set.
    std::vector<SourceMap> maps;
};

/// Whether a material of @p opacity, from 0 to 1, is seen through: 8 bits tell it from 1.
bool isSeenThrough(float opacity);

/**
 * @brief The keys that one animation has for one node.
 *
 * Times are in seconds from the start of the clip.
 */
struct SourceChannel {
    uint32_t               node = 0;  ///< Its index in SourceModel::nodes.
    std::vector<float>     positionTimes;
    std::vector<glm::vec3> positions;
    std::vector<float>     rotationTimes;
    std::vector<glm::quat> rotations;
    std::vector<float>     scaleTimes;
    std::vector<glm::vec3> scales;
};

/**
 * @brief One animation of a model file, with keys to interpolate linearly between.
 */
struct SourceClip {
    float                      duration = 0.0f;
    std::vector<SourceChannel> channels;
};

/**
 * @brief The content of a model file, in the same form for every file format.
 *
 * `nodes[0]` is the root of the file.
 */
struct SourceModel {
    std::vector<SourceNode>     nodes;
    std::vector<SourceMesh>     meshes;
    std::vector<SourceMaterial> materials;
    std::vector<SourceImage>    images;
    std::vector<SourceClip>     clips;

    bool    vertexColors = false;  ///< Whether some mesh of the file has colors in its vertices. They are not read.
    int32_t standIn      = -1;     ///< The index of the material that a reader makes for the parts that have none; -1 when every part has one.
};

/**
 * @brief A file that a parse read, as it was just before.
 */
struct SourceFile {
    std::filesystem::path    path;
    std::optional<FileStamp> stamp;  ///< None for a file that did not exist.
};

/**
 * @brief The result of one parse of a model file.
 */
struct ModelParse {
    std::vector<SourceFile>            files;  ///< The files of filesNamedBy(), the model's own first.
    std::shared_ptr<const SourceModel> model;  ///< Null when the file could not be read.
};

/// Which of the files beside a model filesNamedBy() lists.
enum class ModelFiles {
    Read,      ///< The files that the parser reads: the buffers of a .gltf or a .glb and the material libraries of an OBJ.
    AndImages  ///< Also the image files of the materials.
};

/**
 * @brief The path of a model file and those of the files beside it that it needs.
 *
 * A file that the model names is listed even when it does not exist, so that the cook runs again when it is added.
 *
 * @param path  The model file.
 * @param which Whether its images are in the list.
 * @return The files, starting with @p path, each of them once.
 */
std::vector<std::filesystem::path> filesNamedBy(const std::filesystem::path& path, ModelFiles which);

/**
 * @brief Read a model file.
 *
 * The last ones read are kept, and a kept one is parsed again only when one of its files changed.
 *
 * The result is always right-handed and in meters, with +Y up and V growing upward. The lists keep the order of the file, on which the names of the assets depend. It can be called on a worker when @p path is absolute.
 *
 * @param path The model file.
 * @param ref  Its path in the project, for the log.
 * @return The content of the file. Null, after logging why, when it cannot be read, or when a file that it names has a name that is not UTF-8.
 */
std::shared_ptr<const SourceModel> loadSourceModel(const std::string& path, const std::string& ref);

/**
 * @brief Read a model file as loadSourceModel() does, and also say which files were read.
 *
 * @param path The model file.
 * @param ref  Its path in the project, for the log.
 * @return The model and its files. The files are listed also when there is no model.
 */
ModelParse parseSourceModel(const std::string& path, const std::string& ref);

} // namespace Vkm::Engine
