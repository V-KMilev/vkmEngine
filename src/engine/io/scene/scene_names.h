#pragma once

#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "io/asset/asset_loader.h"

namespace Vkm::Engine {

struct ScriptComponent;

/**
 * @brief Finds the assets and the prefabs that a scene document names, without building the scene.
 *
 * Any thread may call it.
 */
namespace SceneSerializer {

    /**
     * @brief List every asset that a scene names in its components and its behaviors, and in the prefabs that it places or that a behavior names, without loading any.
     *
     * Textures in the fields of components are left out (ComponentSerializer::assetNames).
     *
     * @param doc A scene document. Any other JSON gives no names.
     * @return The kinds and the names, sorted and each once.
     */
    AssetNames assetNames(const nlohmann::json& doc);

    /**
     * @brief List the assets of the project that are named in behaviors whose type no module registered (UnknownBehavior).
     *
     * Every string in them that is the name of an asset counts.
     *
     * @param script The behaviors of an entity, as they were read.
     * @return The kinds and the names.
     */
    AssetNames unknownBehaviorNames(const ScriptComponent& script);

    /**
     * @brief List every prefab that a scene uses.
     *
     * @param doc A scene document. Any other JSON gives no prefabs.
     * @return The paths as the document has them, sorted and each once.
     */
    std::vector<std::string> prefabsOf(const nlohmann::json& doc);

} // namespace SceneSerializer

} // namespace Vkm::Engine
