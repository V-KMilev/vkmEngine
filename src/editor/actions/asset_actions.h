#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "ecs/entity.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"

#include "undo/asset_commands.h"
#include "editor_state.h"

namespace Vkm::Engine {

struct EditorCoreContext;
class Scene;

namespace EditorActions {

/**
 * @brief Delete the file that an asset is in, with every asset in it.
 *
 * This cannot be undone.
 *
 * Call it only outside a play session and for an asset that nothing uses, or it asserts. Refused with a toast when another asset of the file is used, or when the project still names the file. A delete also clears the undo history. The caller drops the asset's picture.
 *
 * @param ec   The frame.
 * @param type The asset's kind.
 * @param key  The asset handle's key.
 * @return Whether it was deleted.
 */
bool deleteAsset(EditorCoreContext& ec, AssetType type, StorageIndex key);

/**
 * @brief Register a copy of @p base as a `.material` file of its own.
 *
 * Save writes the file.
 *
 * @param resources Takes the copy.
 * @param base      The material to copy.
 * @param name      The wanted stem of the file. When it is taken, the copy is "name (2)" and so on.
 * @return The copy, or a null handle when it could not be registered.
 */
MaterialHandle copyMaterial(ResourceManager& resources, MaterialHandle base, const std::string& name);

/**
 * @brief Whether a material is part of a model.
 *
 * It is then read from the model's file, and the editor changes only a copy of it.
 *
 * @param resources Holds the material.
 * @param material  Any handle, valid or not.
 * @return False for a `.material` file, and when the material does not exist.
 */
bool isOfModel(const ResourceManager& resources, MaterialHandle material);

/**
 * @brief Copy @p material, give the copy to @p entity's Mesh if that uses the material, and open the copy's window.
 *
 * @param ec       The frame.
 * @param entity   The entity that the copy is for.
 * @param material The material to copy.
 * @return The copy, or a null handle when it could not be registered.
 */
MaterialHandle forkMaterial(EditorCoreContext& ec, EntityId entity, MaterialHandle material);

/**
 * @brief Copy @p material into a file that no entity uses, and open the copy's window.
 *
 * @param resources Takes the copy.
 * @param state     Its scene is marked as changed.
 * @param material  The material to copy.
 * @return The copy, or a null handle when it could not be registered.
 */
MaterialHandle copyMaterialToEdit(ResourceManager& resources, EditorState& state, MaterialHandle material);

/**
 * @brief Register a copy of the engine's default material under a free name.
 *
 * @param resources Takes the material.
 * @param state     Its scene is marked as changed.
 * @return The new material, or a null handle when it could not be made.
 */
MaterialHandle createNewMaterial(ResourceManager& resources, EditorState& state);

/**
 * @brief Register a flat terrain under a free name.
 *
 * The next save writes its file.
 *
 * @param resources Takes the terrain.
 * @return The new terrain.
 */
TerrainHandle createNewTerrain(ResourceManager& resources);

/**
 * @brief Rename or move the file that an asset is in, as one undo step.
 *
 * Every file of the project that names the old path is written again.
 *
 * @param ec    The frame.
 * @param type  The asset's kind.
 * @param key   The asset handle's key.
 * @param typed A bare file name keeps the folder, and a path from the project's root moves the file.
 * @return Whether the asset was renamed. A toast says why not.
 */
bool renameAsset(EditorCoreContext& ec, AssetType type, StorageIndex key, const std::string& typed);

/**
 * @brief Move a file of the project, as one undo step.
 *
 * Every file of the project that names the old path is written again, and the open world follows too. Refused in a play session.
 *
 * @param ec   The frame.
 * @param from The file, relative to the project.
 * @param to   Its new name.
 * @return Whether it was moved. A toast says why not.
 */
bool moveFile(EditorCoreContext& ec, const std::string& from, const std::string& to);

/**
 * @brief Whether @p entity can take an asset of @p type.
 *
 * @param type   The asset's kind.
 * @param scene  Holds the entity.
 * @param entity The entity to check.
 * @return True when assignAsset() would give the entity such an asset.
 */
bool assignsTo(AssetType type, const Scene& scene, EntityId entity);

/**
 * @brief Give @p entity an asset as one undo step, which is a prefab override in an instance.
 *
 * Call it only when assignsTo() is true.
 *
 * @param ec     Holds the world and the history.
 * @param entity The entity that gets the asset.
 * @param type   The asset's kind.
 * @param key    The asset's slot and generation.
 */
void assignAsset(EditorCoreContext& ec, EntityId entity, AssetType type, StorageIndex key);

} // namespace EditorActions

} // namespace Vkm::Engine
