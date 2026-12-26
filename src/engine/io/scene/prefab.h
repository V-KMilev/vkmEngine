#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "ecs/entity.h"
#include "ecs/prefab_instances.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "io/asset/asset_loader.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;

/**
 * @brief Prefabs: an entity with all its descendants, saved once in a file and used many times.
 *
 * A scene stores an instance as the file's path, the pose, the overrides and the slots of its entities.
 *
 * No function here throws for a prefab that cannot be used: it logs the problem and returns.
 */
namespace Prefab {

    /**
     * @brief Write entities as the list of entities in a document.
     *
     * Each is numbered by its place, plus 1. A reference to one outside the list becomes none, unless @p outside takes it.
     *
     * @param scene     The scene that holds the entities.
     * @param entities  Each parent before its children, and without the entities inside an instance.
     * @param resources The graph that holds their assets.
     * @param whole     An instance that is written like a normal entity and not as a reference, or null.
     * @param outside   Receives the entities outside the list that the components refer to. Their numbers go on after the list's, in this order.
     * @return The entries, in the order of the list.
     */
    nlohmann::json writeEntities(
        const Scene& scene,
        const std::vector<EntityId>& entities,
        const ResourceManager& resources,
        EntityId whole = {},
        std::vector<EntityId>* outside = nullptr
    );

    /**
     * @brief Build the entries that writeEntities() wrote, each on its entity in @p made.
     *
     * @param scene    The scene to build into.
     * @param loader   Turns names into assets.
     * @param entities The entries, in the order of @p made.
     * @param made     One live entity for each entry, without any of the components in it. After them come those that writeEntities() found outside, null where a reference becomes none.
     * @param source   Where the entries came from, for the log.
     * @return False, after logging why, when an entry could not be built. The caller then removes what was built.
     */
    bool buildEntities(
        Scene& scene,
        const Loader& loader,
        const nlohmann::json& entities,
        const std::vector<EntityId>& made,
        const std::string& source
    );

    /**
     * @brief Write overrides as JSON: the uid, then the component, then the field, then the value.
     *
     * @param overrides One whose value is not JSON is left out.
     * @return The JSON object.
     */
    nlohmann::json overridesToJson(const std::vector<PrefabOverride>& overrides);

    /**
     * @brief Read what overridesToJson() wrote.
     *
     * @param overrides A key that is not a uid is dropped with a warning. A level that is not an object throws.
     * @param source    The name of the document, for the warning.
     * @return The overrides.
     */
    std::vector<PrefabOverride> overridesFromJson(const nlohmann::json& overrides, const char* source);

    /**
     * @brief Save an entity and its descendants as a prefab, and make them an instance of it without overrides.
     *
     * @param scene     The scene that holds the subtree.
     * @param root      The top of the subtree.
     * @param path      The file, relative to the project or absolute. The instance stores it as it is given.
     * @param resources The graph that holds the assets.
     * @return False when @p root is dead, when the subtree contains an instance or is part of one, when @p root is an instance that was not built, or when the file could not be written.
     */
    bool save(Scene& scene, EntityId root, const std::string& path, const ResourceManager& resources);

    /**
     * @brief Write the file of a prefab as a text that it had before.
     *
     * The instances follow with refresh().
     *
     * @param path Relative to the project or absolute.
     * @param text The whole file.
     * @return False, after logging why, when the file could not be written. The old one then stays.
     */
    bool writeText(const std::string& path, const std::string& text);

    /**
     * @brief The document of a prefab.
     *
     * The file is parsed again only after it has changed, and in a packaged game never. Any thread may call this.
     *
     * @param path Relative to the project or absolute.
     * @return The document, or null when the file could not be read or was refused.
     */
    std::shared_ptr<const nlohmann::json> document(const std::string& path);

    /**
     * @brief A hash of what a prefab's file says, by which two copies of a game know that theirs is the same.
     *
     * Line ends and spacing do not change it.
     *
     * @param path Relative to the project or absolute.
     * @return The hash, or 0 when the file could not be read or was refused.
     */
    uint32_t fingerprint(const std::string& path);

    /**
     * @brief Whether a prefab has an entity.
     *
     * @param path The prefab file.
     * @param uid  The uid of the entity in the prefab.
     * @return False also when the file could not be read.
     */
    bool definesEntity(const std::string& path, uint32_t uid);

    /**
     * @brief Whether a prefab has a component on one of its entities, so that an override of it can apply.
     *
     * @param path      The prefab file.
     * @param uid       The uid of the entity in the prefab.
     * @param component The component's key in a scene file.
     * @return True when the prefab has that entity and the entity has that component.
     */
    bool definesComponent(const std::string& path, uint32_t uid, const std::string& component);

    /**
     * @brief Make an instance of a prefab at a given pose.
     *
     * @param scene  The scene to build into.
     * @param loader Turns names into assets.
     * @param path   Relative to the project or absolute.
     * @param at     Replaces the root's Transform in the prefab.
     * @return The root of the instance, or null on failure.
     */
    EntityId instantiate(Scene& scene, const Loader& loader, const std::string& path, const Transform& at);

    /**
     * @brief Make an instance of a prefab at the pose that is saved in it.
     *
     * @param scene  The scene to build into.
     * @param loader Turns names into assets.
     * @param path   Relative to the project or absolute.
     * @return The root of the instance, or null on failure.
     */
    EntityId instantiate(Scene& scene, const Loader& loader, const std::string& path);

    /**
     * @brief Load what a spawn of a prefab uses, and what a spawn of each prefab that its behaviors name uses, so that the spawn reads no file.
     *
     * A world does this once for each prefab. One that cannot be built is reported.
     *
     * @param scene  The world that will spawn it. Nothing is added to it.
     * @param loader Turns names into assets.
     * @param path   Relative to the project or absolute. An empty one names none.
     */
    void preload(Scene& scene, const Loader& loader, const std::string& path);

    /// Options of instantiateInto().
    struct Rebuild {
        const BuiltSlots*      slots = nullptr;  ///< Of an earlier build. An entity gets its old slot back if that is still free.
        std::set<std::string>* drift = nullptr;  ///< Receives one message for each override whose place is gone from the prefab.
    };

    /**
     * @brief Build an instance of a prefab on an entity that already exists.
     *
     * @p root keeps its own Transform. The caller adds the @ref PrefabInstance to it first, and the build sets its fileHash.
     *
     * @param scene    The scene to build into.
     * @param loader   Turns names into assets.
     * @param instance The prefab file and the overrides of this instance.
     * @param root     The entity that becomes the root of the instance.
     * @param rebuild  What to keep of an earlier build, and where to report old overrides.
     * @return True when the prefab was read and built.
     */
    bool instantiateInto(
        Scene& scene,
        const Loader& loader,
        const PrefabInstance& instance,
        EntityId root,
        const Rebuild& rebuild = {}
    );

    /**
     * @brief Build an instance again, if its prefab's file is not the one that it was built from.
     *
     * It keeps its pose, its place in the hierarchy and its overrides, and each entity that the file still has keeps its id.
     *
     * An entity or a component that the file does not have is gone.
     *
     * @param scene  The scene that holds the instance.
     * @param loader Turns names into assets.
     * @param root   The root of the instance. Nothing happens for any other entity, or while the file cannot be read or built.
     * @return Whether it was built again.
     */
    bool refresh(Scene& scene, const Loader& loader, EntityId root);

    /**
     * @brief Read one component of an instance's entity again: the prefab's value with the overrides on top.
     *
     * It asks the file system, so do not call it in every frame.
     *
     * @param scene     The scene that holds the entity.
     * @param loader    Turns names into assets.
     * @param instance  The prefab of the instance and all its overrides.
     * @param entity    An entity with a PrefabEntity.
     * @param component The component's key in a scene file.
     * @return False when the prefab lacks the component, for the Transform of the root, and for an entity that no prefab made.
     */
    bool reloadComponent(
        Scene& scene,
        const Loader& loader,
        const PrefabInstance& instance,
        EntityId entity,
        const std::string& component
    );

} // namespace Prefab

} // namespace Vkm::Engine
