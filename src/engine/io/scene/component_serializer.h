#pragma once

#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "ecs/entity.h"
#include "io/asset/asset_loader.h"
#include "io/scene/entity_mapping.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

class BehaviorBase;
class Hierarchy;
class ResourceManager;
class Scene;
struct ScriptComponent;

/**
 * @brief Writes components to JSON and reads them back: the fields in the reflect block and nothing else.
 *
 * An asset is written as its name, and an entity as the number that the file uses for it.
 */
namespace ComponentSerializer {

    /// What save() needs to write references.
    struct Namer {
        const ResourceManager& assets;
        const EntityNamer&     entities;
        bool                   overrides = false;  ///< Writes an entity as an override has it (entityToJson), and not as the plain number of a component's own record.
    };

    /// What load() needs to read references.
    struct Resolver {
        Loader                assets;    ///< Loads what its graph does not hold. A name that nothing serves is kept on its reference (AssetRef::missingName).
        const EntityResolver& entities;  ///< Gives none when the file's number names no entity.
    };

    /**
     * @brief Write a component of VKM_SCENE_COMPONENTS.
     *
     * This and the other templates for a component are defined in rows/component_rows.h, and instantiated for each row by the file of its folder in rows/, so a file that walks the list compiles none of them.
     *
     * @param value The component to write.
     * @param namer Gives the names of its references.
     * @return Its reflected fields, under their names.
     */
    template <typename T>
    nlohmann::json save(const T& value, const Namer& namer);

    /**
     * @brief Read what save(const T&, const Namer&) wrote.
     *
     * A field whose key is missing keeps its value.
     *
     * @param json     As save() returned it.
     * @param value    Receives the fields.
     * @param resolver Turns names back into references.
     */
    template <typename T>
    void load(const nlohmann::json& json, T& value, const Resolver& resolver);

    /**
     * @brief Add the kind and the name of every asset that a component's JSON names, without loading any.
     *
     * Textures are left out, because how one is read is known only with the whole component (textureUseOf).
     *
     * @param json  As save() returned it. A field of the wrong type throws.
     * @param names Receives the kinds and the names.
     */
    template <typename T>
    void assetNames(const nlohmann::json& json, AssetNames& names);

    /**
     * @brief Write the entity's @p T under @p key of @p out, when it has one.
     *
     * @param scene The scene that holds the entity.
     * @param id    The entity.
     * @param key   The component's key, sceneKey<T>().
     * @param out   The entity's components.
     * @param namer Gives the names of its references.
     */
    template <typename T>
    void saveFrom(const Scene& scene, EntityId id, const char* key, nlohmann::json& out, const Namer& namer);

    /**
     * @brief Read @p key of @p src into the entity's @p T, when @p src has it.
     *
     * A @p T that the entity holds already takes the value, as the root of a prefab's instance is read twice.
     *
     * @param src      The entity's components, as saveFrom() wrote them.
     * @param key      The component's key, sceneKey<T>().
     * @param scene    The scene that holds the entity.
     * @param id       The entity.
     * @param resolver Turns names back into references.
     * @throw std::runtime_error naming the component, when its JSON cannot be read.
     */
    template <typename T>
    void loadInto(
        const nlohmann::json& src,
        const char* key,
        Scene& scene,
        EntityId id,
        const Resolver& resolver
    );

    /// Every key that save() can write for a @p T (ReflectJson::shapeOf), with an entity as an override has it (entityToJson).
    template <typename T>
    nlohmann::json shape();

    /**
     * @brief Write a Hierarchy.
     *
     * Only `parent` is written, as the slot of the parent.
     */
    nlohmann::json save(const Hierarchy&);
    /**
     * @brief Read the slot of the parent from a saved Hierarchy.
     *
     * The caller links them once all entities exist.
     *
     * @param json As save(const Hierarchy&) returned it.
     * @return The slot of the parent. 0 or the highest uint32_t for a root.
     */
    uint32_t loadParentIndex(const nlohmann::json& json);

    // The rest is defined by the script system (system/script/scene_script.cpp).

    /**
     * @brief Write a ScriptComponent: each behavior's registered name, and its fields as `properties`.
     *
     * @param script The component to write.
     * @param namer  Gives the names of the references in the behaviors' fields.
     * @return The JSON of the component.
     */
    nlohmann::json save(const ScriptComponent& script, const Namer& namer);

    /**
     * @brief Read what save(const ScriptComponent&, const Namer&) wrote.
     *
     * A behavior of a type that is not registered is kept as an UnknownBehavior.
     *
     * @param json     As save() returned it.
     * @param script   Receives the behaviors, in place of all that it held.
     * @param resolver Turns names back into references. The name of an asset that nothing serves is kept on its reference.
     */
    void load(const nlohmann::json& json, ScriptComponent& script, const Resolver& resolver);

    /**
     * @brief What the names of a behavior's fields begin with in an override (PrefabOverride::field).
     *
     * @param type   The behavior's registered name.
     * @param before How many of the same type come before it on its entity.
     * @return "Lever." for the first Lever, "Lever#2." for the second.
     */
    std::string behaviorPrefix(const std::string& type, size_t before);

    /**
     * @brief The fields of a saved component, each under its name in an override.
     *
     * @param component The component's key.
     * @param saved     As save() returned it.
     * @return Of a ScriptComponent the fields of all its behaviors in one object, and of any other component @p saved.
     */
    nlohmann::json overrideFields(const std::string& component, const nlohmann::json& saved);

    /// Where a saved ScriptComponent has the field that an override names.
    struct BehaviorField {
        nlohmann::json* properties = nullptr;  ///< Of the behavior. Null when the entity has none of that name.
        std::string     type;                  ///< The behavior's.
        std::string     name;                  ///< The field's own, without the behavior's prefix.
    };

    /**
     * @brief Find the behavior that an override's field belongs to.
     *
     * @param script As save(const ScriptComponent&, const Namer&) returned it.
     * @param field  The field's name in the override.
     */
    BehaviorField findBehaviorField(nlohmann::json& script, const std::string& field);

    /**
     * @brief Give each behavior the properties that the same one has elsewhere.
     *
     * @param from A saved ScriptComponent.
     * @param to   Another one. A behavior that @p from does not have keeps its properties.
     */
    void copyProperties(const nlohmann::json& from, nlohmann::json& to);

    /**
     * @brief Every key that a save of a behavior can write (ReflectJson::shapeOf).
     *
     * @param type The behavior's registered name.
     * @return The shape, or null when the type is not registered.
     */
    nlohmann::json behaviorShape(const std::string& type);

    /**
     * @brief Read `properties`, as a saved behavior has them, into a behavior that may be running.
     *
     * @param properties A field whose key is missing keeps its value.
     * @param behavior   Receives the fields.
     * @param resolver   Turns names back into references. The name of an asset that nothing serves is kept on its reference.
     */
    void loadBehavior(const nlohmann::json& properties, BehaviorBase& behavior, const Resolver& resolver);

    /**
     * @brief Add each behavior whose type is not registered, and of the others each key in `properties` that no field reads and each name that an enum does not have.
     *
     * @param script  As save(const ScriptComponent&, const Namer&) returned it.
     * @param missing Receives the types that are not registered. It receives none while no module is loaded, because the host has reported that.
     * @param fields  Receives the keys, as "Script.<type>.<key>".
     * @param names   Receives the names, each after its key.
     */
    void unreadBehaviors(
        const nlohmann::json& script,
        std::set<std::string>& missing,
        std::set<std::string>& fields,
        std::set<std::pair<std::string, std::string>>& names
    );

} // namespace ComponentSerializer

} // namespace Vkm::Engine
