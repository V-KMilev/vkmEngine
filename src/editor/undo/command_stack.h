#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "base/container/storage_index.h"
#include "ecs/entity.h"
#include "resource/asset_type.h"
#include "undo/command.h"
#include "undo/composite_command.h"

namespace Vkm::Engine {

class Scene;
struct EditorState;
struct ScriptComponent;

/// The undo and redo history of the open document, within HISTORY_BYTES.
class CommandStack {
    public:
        static constexpr size_t LEAST_MEMORY  = size_t(8) << 30;    ///< The least memory the editor is made for (docs/features.md, "Tools and platforms").
        static constexpr size_t HISTORY_BYTES = LEAST_MEMORY / 16;  ///< The most bytes the steps may hold, a parked history included. Past it the oldest steps go, but never the newest.

    public:
        CommandStack();
        ~CommandStack();

        CommandStack(const CommandStack& other) = delete;
        CommandStack& operator=(const CommandStack& other) = delete;

        CommandStack(CommandStack && other) = default;
        CommandStack& operator=(CommandStack && other) = default;

        /**
         * @brief Push a command whose change was just made, and clear the redo steps.
         *
         * After the first push of a gesture, each is merged into the top step if Command::tryMerge accepts it.
         *
         * @param cmd Null is ignored.
         */
        void push(std::unique_ptr<Command> cmd);

        /**
         * @brief Begin a gesture that pushes its step only at its end, such as a stroke of a brush.
         *
         * Any other begins with its first push.
         */
        void beginGesture() { m_gesture = Gesture::Begun; }

        /// End the gesture, so that nothing pushed later is merged into the top step.
        void endGesture() { m_gesture = Gesture::None; }

        /**
         * @brief End the gesture unless the same widget still makes it, such as a field that a value is typed into.
         *
         * Call it in every frame in which no mouse button is down.
         *
         * @param widget The id of the active one, or 0 for none.
         */
        void followWidget(uint32_t widget);

        /// Whether a gesture is open, which may change the world again before it ends.
        bool inGesture() const { return m_gesture != Gesture::None; }

        /**
         * @brief Gather every step that is pushed from now on into @p step, so that one undo takes all of them back.
         *
         * End it in the same frame, with endGroup() or dropGroup(). An open gesture ends.
         *
         * @param step It gets the steps.
         */
        void beginGroup(std::unique_ptr<CompositeCommand> step);

        /// Push the step of beginGroup(), unless nothing was gathered.
        void endGroup();

        /**
         * @brief Undo what was gathered since beginGroup(), and drop it.
         *
         * The history is then as it was before.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        void dropGroup(Scene& scene, EditorState& state);

        /**
         * @brief Undo the newest step, if there is one.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        void undo(Scene& scene, EditorState& state);

        /**
         * @brief Redo the step that was undone last, if there is one.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        void redo(Scene& scene, EditorState& state);

        /**
         * @brief Undo the newest step, if there is one, and drop it, so that it cannot be redone.
         *
         * @param scene The open world.
         * @param state What else it may change.
         */
        void retract(Scene& scene, EditorState& state);

        /**
         * @brief Drop all steps, those of a parked history too.
         *
         * A scene with unsaved changes still counts as unsaved.
         */
        void clear();

        /**
         * @brief Record that the scene file holds the world as it is.
         *
         * This also ends the gesture.
         */
        void markSaved();

        /**
         * @brief Record a change that no step holds.
         *
         * The scene then counts as unsaved until the next save, whatever is undone.
         */
        void markChanged();

        /// Whether the scene differs from its last save.
        bool isDirty() const { return m_live.dirty() || (m_parked && m_parked->dirty()); }

        /// Whether anything was changed since park().
        bool editedSincePark() const { return m_parked && m_live.dirty(); }

        /**
         * @brief Put the history aside for a play session and continue with an empty one.
         *
         * Does nothing while one is already parked.
         */
        void park();

        /**
         * @brief Put back the history that park() set aside, if there is one.
         *
         * Restore the world first, with the same entity ids.
         */
        void unpark();

        /**
         * @brief Drop the steps that would put the last build of any of @p rebuilt back (Command::restoresBuild).
         *
         * What they did stands. A scene with unsaved changes still counts as unsaved, and a saved one as saved.
         *
         * @param rebuilt Parts of prefab instances that were built again.
         */
        void forget(const std::vector<EntityId>& rebuilt);

        /**
         * @brief Whether an undo or a redo would change what an asset holds (Command::changesAsset).
         *
         * The steps of a parked history do not count.
         *
         * @param type The asset's kind.
         * @param key  The asset handle's key.
         * @return True when one of the steps would.
         */
        bool changesAsset(AssetType type, StorageIndex key) const;

        /**
         * @brief Call @p fn on each ScriptComponent that a step holds, in a parked history too.
         *
         * @param fn Called once for each.
         */
        void forEachScript(const std::function<void(ScriptComponent&)>& fn);

        /**
         * @brief The step that the next push could merge into, or null.
         */
        const Command* mergeTarget() const {
            const bool open = m_gesture == Gesture::Pushed && !m_live.undo.empty();
            return open ? m_live.undo.back().command.get() : nullptr;
        }

        /// The step that undo() would take back, or null.
        const Command* newest() const { return m_live.undo.empty() ? nullptr : m_live.undo.back().command.get(); }

        bool canUndo() const { return !m_live.undo.empty(); }
        bool canRedo() const { return !m_live.redo.empty(); }

        /**
         * @brief The label of a step that undo would take back.
         *
         * @param back How many steps before the newest one.
         * @return The label, or null when there is no such step.
         */
        const char* undoLabel(size_t back = 0) const;

        /**
         * @brief The label of a step that redo would make again.
         *
         * @param ahead How many steps after the next one.
         * @return The label, or null when there is no such step.
         */
        const char* redoLabel(size_t ahead = 0) const;

        size_t undoDepth() const { return m_live.undo.size(); }
        size_t redoDepth() const { return m_live.redo.size(); }

        /**
         * @brief A counter that changes whenever the steps do.
         *
         * An edit that goes into the open step without a push does not change it (TerrainEditCommand::apply).
         */
        uint64_t revision() const { return m_revision; }

    private:
        enum class Gesture : uint8_t {
            None,
            Begun,   ///< It has pushed no step yet.
            Pushed,  ///< The top step is of it, and the next push may merge into that one.
        };

        /**
         * @brief A step.
         *
         * Each that changes the scene has a serial of its own. One that does not has the serial of the step before it, because the scene is the same.
         */
        struct Step {
            std::unique_ptr<Command> command;
            uint64_t                 serial = 0;
        };

        /// One history: its steps, and where it was at the last save.
        struct History {
            std::vector<Step> undo;
            std::vector<Step> redo;
            uint64_t          floor   = 0;      ///< The serial of the newest step dropped for memory. It stands for the state with no undo step left.
            uint64_t          saved   = 0;      ///< The serial of the top step at the last save.
            bool              changed = false;  ///< Something changed outside the steps since the save.

            /// The serial of the top step, which stands for the current state.
            uint64_t top() const { return undo.empty() ? floor : undo.back().serial; }

            /// Whether the current state differs from the saved one.
            bool dirty() const { return top() != saved || changed; }

            /// The bytes of all steps, the undone ones too.
            size_t bytes() const;
        };

    private:
        /// Drop the oldest steps past HISTORY_BYTES, but never the newest.
        void dropPastLimit();

    private:
        History                m_live;
        std::optional<History> m_parked;           ///< The history from before Play, while a play session runs.
        Gesture                m_gesture     = Gesture::None;
        uint32_t               m_widget      = 0;  ///< The one of the last followWidget().
        uint64_t               m_revision    = 0;
        uint64_t               m_serials     = 0;  ///< The serial of the last step that changes the scene. None of those has 0.
        bool                   m_limitLogged = false;

        std::unique_ptr<CompositeCommand> m_group;  ///< Gathers what is pushed, from beginGroup() on. Null outside a group.
};

} // namespace Vkm::Engine
