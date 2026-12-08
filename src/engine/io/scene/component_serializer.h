#pragma once

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "base/reflect/reflect.h"
#include "io/asset/asset_loader.h"
#include "io/scene/entity_mapping.h"
#include "ecs/settings/environment.h"
#include "io/json/reflect_json.h"
#include "resource/asset_type.h"
#include "io/scene/scene_components.h"

namespace Vkm::Engine {

class Scene;

class ResourceManager;

/**
 * @brief Writes components to JSON and reads them back: the fields in the reflect block and nothing else. An asset is written as its name, and an entity as the number that the file uses for it.
 */
namespace ComponentSerializer {

    /**
     * @brief Write a reflected value that refers to no assets and no entities, such as a block of a scene's settings.
     *
     * @param value The value to write.
     * @return Its reflected fields, under their names.
     */
    template <typename T>
    nlohmann::json save(const T& value) {
        static_assert(Reflect::IS_REFLECTED<T>, "a component with no reflect block has a save of its own");
        return ReflectJson::saveFields(value, ReflectJson::PlainData{});
    }

    /**
     * @brief Read what save(const T&) wrote. A field whose key is missing keeps its value.
     *
     * @param json  As save() returned it.
     * @param value Receives the fields.
     */
    template <typename T>
    void load(const nlohmann::json& json, T& value) {
        static_assert(Reflect::IS_REFLECTED<T>, "a component with no reflect block has a load of its own");
        ReflectJson::loadFields(json, value, ReflectJson::PlainData{});
    }

    /// What save() needs to write references.
    struct Namer {
        const ResourceManager& assets;
        const EntityNamer&     entities;
    };

    /// What load() needs to read references.
    struct Resolver {
        Loader                assets;    ///< Loads what its graph does not hold. A name that nothing serves is kept on its reference (AssetRef::missingName).
        const EntityResolver& entities;  ///< Gives none when the file's number names no entity.
    };

    /**
     * @brief Write a component of VKM_SCENE_COMPONENTS.
     *
     * @param value The component to write.
     * @param namer Gives the names of its references.
     * @return Its reflected fields, under their names.
     */
    template <typename T>
    nlohmann::json save(const T& value, const Namer& namer);

    /**
     * @brief Read what save(const T&, const Namer&) wrote. A field whose key is missing keeps its value.
     *
     * @param json     As save() returned it.
     * @param value    Receives the fields.
     * @param resolver Turns names back into references.
     */
    template <typename T>
    void load(const nlohmann::json& json, T& value, const Resolver& resolver);

    /**
     * @brief Add the kind and the name of every asset that a component's JSON names, without loading any. Textures are left out, because how one is read is known only with the whole component (textureUseOf).
     *
     * @param json  As save() returned it. A field of the wrong type throws.
     * @param names Receives the kinds and the names.
     */
    template <typename T>
    void assetNames(const nlohmann::json& json, AssetNames& names);

    /**
     * @brief Write a Hierarchy. Only `parent` is written, as the slot of the parent.
     */
    nlohmann::json save(const Hierarchy&);
    /**
     * @brief Read the slot of the parent from a saved Hierarchy. The caller links them once all entities exist.
     *
     * @param json As save(const Hierarchy&) returned it.
     * @return The slot of the parent. 0 or the highest uint32_t for a root.
     */
    uint32_t loadParentIndex(const nlohmann::json& json);

    /**
     * @brief Write a ScriptComponent: each behavior's registered name, and its fields as `properties`. Defined by the script system (system/script/scene_script.cpp).
     *
     * @param script    The component to write.
     * @param resources The graph that holds the assets in the behaviors' fields.
     * @return The JSON of the component.
     */
    nlohmann::json save(const ScriptComponent& script, const ResourceManager& resources);

    /**
     * @brief Read what save(const ScriptComponent&, const ResourceManager&) wrote. A behavior of a type that is not registered is kept as an UnknownBehavior.
     *
     * @param json   As save() returned it.
     * @param script Receives the behaviors, in place of all that it held.
     * @param loader Turns names into assets. A name that nothing serves is kept on its reference.
     */
    void load(const nlohmann::json& json, ScriptComponent& script, const Loader& loader);

    /**
     * @brief Add every key in a behavior's `properties` that no field of its type reads, as "Script.<type>.<key>". A type that is not registered adds none.
     *
     * @param script As save(const ScriptComponent&, const ResourceManager&) returned it.
     * @param out    Receives the keys.
     */
    void unreadBehaviorFields(const nlohmann::json& script, std::set<std::string>& out);

} // namespace ComponentSerializer

} // namespace Vkm::Engine
