#pragma once

#include <cstddef>
#include <functional>
#include <vector>

#include "base/container/storage_index.h"
#include "ecs/entity.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;
struct ScriptComponent;

/**
 * @brief A change made in the editor that can be undone and redone.
 *
 * It is pushed after the change was made.
 */
class Command {
    public:
        Command() = default;
        virtual ~Command() = default;

        Command(const Command& other) = delete;
        Command& operator=(const Command& other) = delete;

        Command(Command && other) = delete;
        Command& operator=(Command && other) = delete;

    public:
        /**
         * @brief Make the change again after it was undone.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        virtual void redo(Scene& scene, EditorState& state) = 0;

        /**
         * @brief Take back the change.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        virtual void undo(Scene& scene, EditorState& state) = 0;

        /**
         * @brief Whether the last undo or redo could not be done.
         *
         * The history drops such a step.
         *
         * @return True when it changed nothing.
         */
        virtual bool refused() const { return false; }

        /**
         * @brief The name that the Undo and Redo entries show.
         *
         * @return A literal, or another text that outlives the command.
         */
        virtual const char* label() const = 0;

        /**
         * @brief The memory the step holds, in bytes: the object, and the capacity of every array (docs/editor/worlds-and-undo.md, "Undo and redo").
         *
         * @return At least the size of the command's object.
         */
        virtual size_t bytes() const = 0;

        /**
         * @brief Whether the change is one that a save of the scene writes.
         *
         * @return False for one that project.json holds, which leaves the scene as saved as it was.
         */
        virtual bool changesScene() const { return true; }

        /**
         * @brief Whether undoing or redoing this step would change what an asset holds.
         *
         * @param type The asset's kind.
         * @param key  The asset handle's key.
         * @return True when it would.
         */
        virtual bool changesAsset(AssetType type, StorageIndex key) const { return false; }

        /**
         * @brief Take @p incoming into this step, if both change the same thing.
         *
         * Called only within one gesture.
         *
         * @param incoming The step being pushed.
         * @return True when this step took it.
         */
        virtual bool tryMerge(Command& incoming) { return false; }

        /**
         * @brief Whether undoing or redoing this step would act on @p entity.
         *
         * @param entity The entity.
         * @return True when it would.
         */
        virtual bool addresses(EntityId entity) const { return false; }

        /**
         * @brief Whether the step puts a part of a prefab instance, or a component of it, back whole, as it was when the step was made.
         *
         * In an instance that was built again since, that is the old build.
         *
         * @param entity The part.
         * @return True when it does.
         */
        virtual bool restoresBuild(EntityId entity) const { return false; }

        /**
         * @brief Call @p fn on each ScriptComponent that the step holds.
         *
         * A reload of the game's code carries them over to the new build.
         *
         * @param fn Called once for each.
         */
        virtual void forEachScript(const std::function<void(ScriptComponent&)>& fn) {}
};

/// The bytes of the capacity of @p values, without what the elements hold outside themselves.
template <typename T>
size_t capacityBytes(const std::vector<T>& values) {
    return values.capacity() * sizeof(T);
}

/**
 * @brief Say in the log and in a toast that the step @p label did nothing.
 *
 * @param state Gets the toast.
 * @param label Its label.
 * @param why   Completes the text "'<label>' skipped: <why>".
 */
void skipStep(EditorState& state, const char* label, const char* why);

} // namespace Vkm::Engine
