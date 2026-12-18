#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct EditorCoreContext;
struct EditorState;

namespace EditorActions {

/**
 * @brief The project's prefabs.
 *
 * @return Their paths relative to the project, sorted.
 */
std::vector<std::string> listPrefabs();

/**
 * @brief Write @p entity's subtree to a file in prefabs/, and make @p entity an instance of it. An instance is written over its own file.
 *
 * @param ec     The frame. Its toasts tell the result.
 * @param entity The root of the subtree.
 * @return True when the prefab was written.
 */
bool saveAsPrefab(EditorCoreContext& ec, EntityId entity);

/**
 * @brief Make a prefab instance an ordinary subtree, as one undo step.
 *
 * @param ec   The frame.
 * @param root The root of the instance.
 */
void unpackPrefab(EditorCoreContext& ec, EntityId root);

/**
 * @brief Build an instance of a prefab at the top of the scene and select it, as one undo step.
 *
 * @param ec   The frame.
 * @param path The prefab's file, relative to the project or absolute.
 * @param at   The position of its root in the world.
 * @return The root of the instance, or null when it could not be built.
 */
EntityId placePrefab(EditorCoreContext& ec, const std::string& path, const glm::vec3& at);

} // namespace EditorActions

} // namespace Vkm::Engine
