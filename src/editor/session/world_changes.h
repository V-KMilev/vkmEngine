#pragma once

#include <cstdint>
#include <deque>
#include <string>

namespace Vkm::Engine {

struct EditorCoreContext;
struct EditorState;
struct FrameContext;
struct Project;
class PlaySession;
class ScriptModule;

/// A change of the world, or of the play session in it.
enum class WorldChange : uint8_t {
    None,
    New,
    Open,         ///< Opens the scene file given with it.
    OpenProject,  ///< Opens the project folder given with it.
    Recover,      ///< Opens the crash copy of the scene that the change names, in place of the open one.
    Quit,
    Stop,         ///< Puts back the world from before Play.
    Restart,      ///< Stop, and then Play again.
    ReloadCode,   ///< Loads the new build of the gameplay module.
};

/**
 * @brief The one queue of the world changes, which are made before the editor's UI frame.
 *
 * They are made one at a time, in the order they were asked for, but Quit goes first.
 *
 * The user is asked first when a change would lose unsaved work. The play session is stopped before a change is made, but Quit does not stop it. A change also waits for a world that is still loading.
 */
class WorldChanges {
    public:
        WorldChanges() = default;
        ~WorldChanges() = default;

        WorldChanges(const WorldChanges& other) = delete;
        WorldChanges& operator=(const WorldChanges& other) = delete;

        WorldChanges(WorldChanges && other) = delete;
        WorldChanges& operator=(WorldChanges && other) = delete;

    public:
        /**
         * @brief Add @p change to the queue.
         *
         * One that waits already is not added again. Quit goes first, and replaces the first waiting change if that one would lose work.
         *
         * @param change The change.
         * @param target The scene file for Open and Recover, the project's folder for OpenProject, else empty.
         */
        void request(WorldChange change, std::string target = {});

        /**
         * @brief Make the first waiting change once no unsaved work is in the way and no world is loading.
         *
         * Quit waits for a loading world only when it saves first. Call it every frame, before the ImGui frame begins.
         *
         * @param ec     The frame.
         * @param module The gameplay module, which a change may replace.
         */
        void resolve(EditorCoreContext& ec, ScriptModule& module);

        /**
         * @brief Pause a running game while a change waits, except while the user is asked about unsaved changes, and let it run on when none waits.
         *
         * Call it when nothing else in the frame can ask for a change.
         *
         * @param ctx   The frame.
         * @param state Holds the unsaved changes.
         * @param play  The session to pause.
         */
        void pauseGameForChange(FrameContext& ctx, const EditorState& state, PlaySession& play) const;

        /**
         * @brief Turn a game's quit() into Stop and its restartScene() into Restart, from now on.
         *
         * @param ctx   It must live longer than the editor.
         * @param state Holds the queue.
         * @param play  The session that is paused while the change waits.
         */
        static void answerGame(FrameContext& ctx, EditorState& state, PlaySession& play);

        /**
         * @brief Whether a change waits for the user's answer about unsaved changes.
         *
         * @param state  Holds the scene's history and the project as saved.
         * @param edited The session's project.
         */
        bool waitsOnPrompt(const EditorState& state, const Project& edited) const;

        /**
         * @brief The prompt's Save was chosen.
         *
         * resolve() saves, and goes on with the change.
         */
        void save() { m_stage = Stage::Save; }

        /**
         * @brief The prompt's Don't Save was chosen.
         *
         * The unsaved changes are lost when the change is made, and stay when it fails.
         */
        void discard() { m_stage = Stage::Run; }

        /**
         * @brief The prompt was canceled or closed.
         *
         * The change is dropped.
         */
        void cancel() { next(); }

        /**
         * @brief The Save As dialog of the prompt's Save was closed without writing.
         *
         * The change is dropped.
         */
        void withdrawSave() {
            if (m_stage == Stage::Saving) next();
        }

        /**
         * @brief Whether the waiting change would lose unsaved changes of the scene.
         *
         * @param state Holds the scene's history.
         * @return False also when no change waits, and while the old world is already being replaced.
         */
        bool losesScene(const EditorState& state) const;

        /**
         * @brief Whether the waiting change would lose edits of the project's settings.
         *
         * @param state  Holds the project as saved.
         * @param edited The session's project.
         */
        bool losesProject(const EditorState& state, const Project& edited) const;

        /**
         * @brief The first waiting change.
         *
         * None when there is none.
         */
        WorldChange pending() const {
            return m_waiting.empty() ? WorldChange::None : m_waiting.front().change;
        }

    private:
        /// A change that was asked for.
        struct Asked {
            WorldChange change;
            std::string target;  ///< As given to request().
        };

        /// The first waiting change is undecided, its Save was chosen, its Save was started, or it is ready to be made.
        enum class Stage : uint8_t { Ask, Save, Saving, Run };

    private:
        /// Whether the waiting change would lose any unsaved work.
        bool loses(const EditorState& state, const Project& edited) const;

        /**
         * @brief Make the change @p asked.
         *
         * The play session is stopped first, but not for Quit, and for OpenProject only once the project opens.
         *
         * @param ec     The frame.
         * @param module As for resolve().
         * @param asked  The change.
         */
        void perform(EditorCoreContext& ec, ScriptModule& module, const Asked& asked);

        /// Remove the first change, at any stage, so that the next one has its turn.
        void next() {
            if (!m_waiting.empty()) m_waiting.pop_front();
            m_stage = Stage::Ask;
        }

    private:
        std::deque<Asked> m_waiting;             ///< In the order they are made.
        Stage             m_stage = Stage::Ask;  ///< Of the first waiting change.

        bool m_leavingWorld = false;  ///< The old world's changes were saved or given up, and the next world is loading.
};

} // namespace Vkm::Engine
