#pragma once

#include <cstdint>
#include <optional>

namespace Vkm::Engine {

class CommandStack;
class ResourceManager;
class Scene;

/**
 * @brief Identifies the state of the world that a cached value was worked out from (docs/editor/worlds-and-undo.md, "Undo and redo").
 */
struct WorldStamp {
    uint64_t world   = 0;  ///< Scene::epoch. It changes when another world opens, and when Stop brings the authored one back.
    uint64_t history = 0;  ///< CommandStack::revision.
    uint64_t assets  = 0;  ///< ResourceManager::revision.

    bool operator==(const WorldStamp& other) const {
        return world == other.world && history == other.history && assets == other.assets;
    }
    bool operator!=(const WorldStamp& other) const { return !(*this == other); }

    /**
     * @brief The stamp of the world as it is now.
     *
     * @param scene     The world.
     * @param history   Its undo history.
     * @param resources The assets it names.
     */
    static WorldStamp of(const Scene& scene, const CommandStack& history, const ResourceManager& resources);
};

/**
 * @brief Whether a value worked out of the world at @p made is still right.
 *
 * During play it never is, because the game changes the world outside the undo history.
 *
 * @param made    The stamp of the value, or nothing if it was never worked out.
 * @param now     The world's stamp now.
 * @param playing Whether a play session runs.
 */
inline bool stands(const std::optional<WorldStamp>& made, const WorldStamp& now, bool playing) {
    return !playing && made && *made == now;
}

/**
 * @brief Whether a value worked out now stays right past this frame: no play session runs, and no gesture holds the history open.
 *
 * @param history The world's undo history.
 * @param playing Whether a play session runs.
 */
bool settled(const CommandStack& history, bool playing);

} // namespace Vkm::Engine
