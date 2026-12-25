#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "io/asset/asset_loader.h"

namespace Vkm::Engine {

class AssetSet;
class Scene;

namespace SceneSerializer {
class SceneBuild;
}

/**
 * @brief Loads a scene file in two parts: off the frame the files are read, and on it the scene is built in steps and swapped in.
 *
 * docs/io/inside.md, "Loading a scene", says how.
 */
class SceneLoad {
    public:
        /**
         * @brief Start to load a scene.
         *
         * Call it on the frame.
         *
         * @param path   Absolute or relative to the project.
         * @param loader How the named assets are loaded. Its graph must live longer than the load.
         */
        SceneLoad(const std::string& path, const Loader& loader);

        /// Before finish(), the assets that the build has added stay in the graph, for the next load to keep or drop.
        ~SceneLoad();

        SceneLoad(const SceneLoad& other) = delete;
        SceneLoad& operator=(const SceneLoad& other) = delete;

        SceneLoad(SceneLoad && other) = delete;
        SceneLoad& operator=(SceneLoad && other) = delete;

    public:
        /// Whether the work off the frame is done, so that build() and finish() do not wait.
        bool ready() const;

        /**
         * @brief Whether the scene is completely built, so that finish() only swaps it in.
         *
         * Call it once ready() is true.
         */
        bool built() const;

        /**
         * @brief Build one step of the scene.
         *
         * Call it on the frame's thread, once ready() is true.
         */
        void step();

        /**
         * @brief Build what is left of the scene, on the frame's thread.
         *
         * It waits for the work off the frame, or does it when no worker has begun it.
         *
         * @return False, after logging why, when the scene could not be loaded. The assets that the build added are then out of the graph again. A second call returns the same.
         */
        [[nodiscard]] bool build();

        /**
         * @brief Build what is left as build() does, swap the scene in, and drop the assets that the new world does not use.
         *
         * Call it once, on the frame's thread. Assets whose files have changed are read again.
         *
         * @param scene    The scene to replace.
         * @param retained Assets to keep although the new world does not use them, or null.
         * @return What build() returns. When false, @p scene is unchanged.
         */
        bool finish(Scene& scene, const AssetSet* retained = nullptr);

        /**
         * @brief The fingerprint of the world (fingerprintWorld).
         *
         * Zero until ready(), and when the file could not be read.
         */
        uint64_t fingerprint() const;

        /// The absolute path of the scene file.
        const std::string& path() const;

    private:
        struct State;

    private:
        /// Everything that waits for a file.
        static void readOffFrame(State& load);

        /// Do the work off the frame, unless it has begun or the load is gone, and then wait until it has ended.
        static void runOrWait(State& load);

        /**
         * @brief The build of @p load.
         *
         * The first call begins it.
         */
        static SceneSerializer::SceneBuild& building(State& load);

    private:
        std::shared_ptr<State> m_state;  ///< Shared with the task off the frame, which can outlive the load.
};

} // namespace Vkm::Engine
