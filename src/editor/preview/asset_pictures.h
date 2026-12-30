#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/container/storage_index.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset_type.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

struct AudioClipAsset;
class EditorCook;
class PoseBuffer;
struct PoseSample;
class PreviewCache;
class ResourceManager;

/**
 * @brief The picture of a loaded asset, for a tile, a picker or a slot.
 *
 * It is made again when what it shows has changed (PreviewCache).
 *
 * @param previews  Holds the picture.
 * @param resources Holds the asset and what its picture draws.
 * @param type      The asset's kind.
 * @param key       The asset, which must be loaded.
 * @param version   Its Resource::version.
 * @return The picture, or 0 while there is none. A font never has one.
 */
GpuTextureId assetPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    AssetType type,
    StorageIndex key,
    uint64_t version
);

/**
 * @brief Whether an asset of @p type has a picture that can play.
 *
 * @param type The asset's kind.
 * @return True when playingPicture() can draw one.
 */
bool picturePlays(AssetType type);

/**
 * @brief The picture of a loaded asset that plays, drawn again at every call.
 *
 * @param previews  Draws the picture. Call PreviewCache::reserve first.
 * @param resources Holds the asset and what its picture draws.
 * @param type      A kind that picturePlays() accepts.
 * @param key       The asset, which must be loaded.
 * @param seconds   How long it has played. A clip loops.
 * @return The picture, or 0 when there is none to draw.
 */
GpuTextureId playingPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    AssetType type,
    StorageIndex key,
    float seconds
);

/**
 * @brief The material that a mesh's model gives it, loaded when it is not yet.
 *
 * One whose file has changed waits for the cook, because a load would cook it in this frame.
 *
 * @param resources Takes the material.
 * @param name      MeshAsset::material.
 * @return Null when @p name is empty, and when the material does not load.
 */
MaterialHandle ownMaterial(ResourceManager& resources, const std::string& name);

/**
 * @brief The meshes rigged to @p rig, posed by @p sample.
 *
 * @param resources Holds the meshes.
 * @param rig       It must pass findSkeletonFault.
 * @param sample    A clip that fits @p rig, and the time in it. Null gives the bind pose.
 * @param pose      A buffer for the pose.
 * @return A draw for each mesh, without a material. Empty when no mesh is rigged to @p rig.
 */
std::vector<PreviewDraw> posedFigure(
    const ResourceManager& resources,
    const SkeletonAsset& rig,
    const PoseSample& sample,
    PoseBuffer& pose
);

/**
 * @brief The bones of @p rig in its bind pose, each a slim double pyramid.
 *
 * Each call replaces the hidden mesh of the one before.
 *
 * @param resources Takes the mesh.
 * @param rig       It must pass findSkeletonFault.
 * @param pose      A buffer for the pose.
 * @return The figure. Empty when no bone has a parent and a length.
 */
PreviewDraw boneFigure(ResourceManager& resources, const SkeletonAsset& rig, PoseBuffer& pose);

/**
 * @brief The ground of @p terrain, every chunk at its coarsest level.
 *
 * Each call replaces the hidden assets of the one before.
 *
 * @param resources Takes the chunks' meshes, the weight map and the material.
 * @param terrain   The terrain.
 * @return A draw for each chunk.
 */
std::vector<PreviewDraw> terrainGround(ResourceManager& resources, TerrainHandle terrain);

/**
 * @brief How loud @p clip is over its length, as a row of bars.
 *
 * @param clip The sound.
 * @param side The picture's edge, in pixels.
 * @return side x side RGBA8 pixels, with the bottom row first.
 */
std::vector<uint8_t> soundPicture(const AudioClipAsset& clip, uint32_t side);

/// What the picture of a prefab draws, and what its rigs were posed from, each with its Resource::version then.
struct PrefabFigure {
    std::vector<PreviewDraw> draws = {};  ///< One for each visible entity with a mesh and a material.

    std::vector<std::pair<SkeletonHandle, uint64_t>>      skeletons = {};
    std::vector<std::pair<AnimationClipHandle, uint64_t>> clips     = {};

    bool built = false;  ///< False until refreshFigure() has built it.

    std::optional<std::weak_ptr<void>> cook = {};  ///< The job that cooks what the prefab names, alive until it has ended. None when the cook was not asked.
};

/**
 * @brief The meshes of the prefab at @p path as it stands in a scene before Play (poseAtRest), one with a rig turned to show its front.
 *
 * @param resources Where the prefab's assets are loaded. One that is not cooked is cooked in this call.
 * @param path      The prefab file, relative to the project's root.
 * @return The figure. Empty when the prefab cannot be read.
 */
PrefabFigure prefabFigure(ResourceManager& resources, const std::string& path);

/**
 * @brief Build @p figure unless it stands: all that it draws is loaded, and the skeletons and clips that it was posed from are as they were.
 *
 * What the prefab names and is not cooked goes to the cook first, so that no frame waits for it. A later call then builds the figure.
 *
 * @param figure    The caller keeps it from one call to the next. A new one for a prefab whose file has changed.
 * @param cook      The project's cook.
 * @param resources Where the prefab's assets are loaded.
 * @param path      The prefab file, relative to the project's root.
 * @return Whether this call built it or asked the cook.
 */
bool refreshFigure(
    PrefabFigure& figure,
    EditorCook& cook,
    ResourceManager& resources,
    const std::string& path
);

/**
 * @brief The picture of the prefab at @p path.
 *
 * @param previews  Holds the picture, under PreviewCache::prefabKey.
 * @param resources Holds what the figure draws.
 * @param path      The prefab file, relative to the project's root.
 * @param figure    From refreshFigure(). While it does not stand, the picture stays as it is.
 * @return The picture, or 0 while there is none yet.
 */
GpuTextureId prefabPicture(
    PreviewCache& previews,
    ResourceManager& resources,
    const std::string& path,
    const PrefabFigure& figure
);

} // namespace Vkm::Engine
