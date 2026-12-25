#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "ecs/entity.h"
#include "io/asset/asset_loader.h"
#include "io/scene/entity_mapping.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;

/**
 * @brief Saves a Scene as JSON and loads it.
 *
 * Components name their assets, and each entity gets the slot that it was saved from.
 *
 * A load builds the new scene apart from the live one, and swaps it in only when everything succeeded.
 */
namespace SceneSerializer {
    /**
     * @brief Write the components of an entity that a scene saves.
     *
     * @param scene     The scene that holds the entity.
     * @param id        The entity to write.
     * @param out       The JSON object to fill, with one key for each component.
     * @param resources The graph that holds the assets.
     * @param name      Gives the number of each entity that the components refer to.
     */
    void saveComponents(
        const Scene& scene,
        EntityId id,
        nlohmann::json& out,
        const ResourceManager& resources,
        const EntityNamer& name
    );

    /**
     * @brief Add to an entity every component that @p src has, except its Hierarchy.
     *
     * The assets that they name load with them, and so does what a spawn of each prefab that a behavior names uses (Prefab::preload).
     *
     * The caller links the parents once all entities exist.
     *
     * @param src     As saveComponents() filled it.
     * @param scene   The scene that holds the entity.
     * @param entity  The entity that gets the components.
     * @param loader  Turns names into assets.
     * @param resolve Turns the numbers in the file into entities.
     */
    void loadComponents(
        const nlohmann::json& src,
        Scene& scene,
        EntityId entity,
        const Loader& loader,
        const EntityResolver& resolve
    );

    /**
     * @brief Builds the scene of a document in steps, in a scene of its own that is swapped in when it is complete.
     *
     * All of it runs on the frame's thread.
     *
     * The order is fixed, so the scene is the same however the steps are spread over frames.
     */
    class SceneBuild {
        public:
            /**
             * @brief Prepare to build @p doc.
             *
             * Nothing is built before step() or finish().
             *
             * @param doc    A scene document. It must live longer than the build.
             * @param loader How to load the named assets.
             * @param source The name of the document, for the log.
             */
            SceneBuild(const nlohmann::json& doc, const Loader& loader, std::string source);
            ~SceneBuild();

            SceneBuild(const SceneBuild& other) = delete;
            SceneBuild& operator=(const SceneBuild& other) = delete;

            SceneBuild(SceneBuild && other) = delete;
            SceneBuild& operator=(SceneBuild && other) = delete;

        public:
            /// Whether the build has ended: it is complete, or it has failed and logged why.
            bool done() const;

            /**
             * @brief Build one entity, one instance or the components of one entry, or end a phase.
             *
             * It does nothing once done() is true.
             */
            void step();

            /**
             * @brief Build what is left.
             *
             * False, after logging why, when the build failed.
             */
            [[nodiscard]] bool build();

            /**
             * @brief Build what is left, and swap the new scene in.
             *
             * Call it once. It destroys the old world.
             *
             * @param scene The scene to replace.
             * @return What build() returns. When false, @p scene is unchanged.
             */
            [[nodiscard]] bool finish(Scene& scene);

        private:
            struct State;

        private:
            std::unique_ptr<State> m_state;  ///< Null after finish().
    };

    /**
     * @brief Save a scene to a file.
     *
     * @param scene     The scene to write.
     * @param resources The graph that holds its assets.
     * @param path      The file.
     * @return False, after logging why, when the file could not be written.
     */
    [[nodiscard]] bool save(const Scene& scene, const ResourceManager& resources, const std::string& path);

    /**
     * @brief Load a scene file all at once, as a SceneLoad that is finished immediately.
     *
     * @param scene  The scene to replace.
     * @param loader How to load the named assets. Its graph then keeps only those that the new world uses.
     * @param path   The file.
     * @return False, after logging why, when the load failed. @p scene is then unchanged.
     */
    [[nodiscard]] bool load(Scene& scene, const Loader& loader, const std::string& path);

    /**
     * @brief Write a scene to a string, with the same content as save().
     *
     * @param scene     The scene to write.
     * @param resources The graph that holds its assets.
     * @return The document as text.
     */
    std::string saveToString(const Scene& scene, const ResourceManager& resources);

    /**
     * @brief Load a scene from a string that saveToString() made.
     *
     * No asset is dropped from the graph, so every handle into it stays valid.
     *
     * @param text      As saveToString() returned it.
     * @param scene     The scene to replace. It changes only on success.
     * @param resources The graph. It gets the named assets that it does not hold yet.
     * @return False, after logging why, when the load failed.
     */
    [[nodiscard]] bool loadFromString(const std::string& text, Scene& scene, ResourceManager& resources);

} // namespace SceneSerializer

} // namespace Vkm::Engine
