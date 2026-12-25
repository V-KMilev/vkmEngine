#pragma once

#include "session/play_snapshot.h"
#include "session/scene_session.h"

namespace Vkm::Engine {

class AudioSystem;
class Clock;
struct EditorState;
struct FrameContext;

/**
 * @brief The play session, from Play until Stop.
 */
class PlaySession {
    public:
        /**
         * @brief Make a play session for the world of @p world.
         *
         * @param world Puts the world back at Stop.
         * @param audio Pauses and resumes the sounds.
         */
        PlaySession(SceneSession& world, AudioSystem& audio);
        ~PlaySession() = default;

        PlaySession(const PlaySession& other) = delete;
        PlaySession& operator=(const PlaySession& other) = delete;

        PlaySession(PlaySession && other) = delete;
        PlaySession& operator=(PlaySession && other) = delete;

    public:
        /**
         * @brief Start a session from a copy of the world, or resume a paused one.
         *
         * @param ctx   The frame.
         * @param state Its marks and its undo history are put aside until Stop.
         */
        void play(FrameContext& ctx, EditorState& state);

        /**
         * @brief Pause the running session or resume the paused one, with its sounds.
         *
         * Does nothing outside a session.
         *
         * @param ctx The frame.
         */
        void togglePause(FrameContext& ctx);

        /**
         * @brief Run one fixed tick and stay paused.
         *
         * Starts a session if none runs.
         *
         * @param ctx   The frame.
         * @param state As for play().
         */
        void step(FrameContext& ctx, EditorState& state);

        /**
         * @brief End the session and put back the world from before Play.
         *
         * Do not call it inside the editor's ImGui frame (WorldChange::Stop).
         *
         * @param ctx   The frame.
         * @param state Gets back its history and marks.
         */
        void stop(FrameContext& ctx, EditorState& state);

        /**
         * @brief Play again from the world from before Play, as a game's restartScene() asks there (WorldChange::Restart).
         *
         * Does nothing outside a session.
         *
         * What the game carries and the player's choices stay, as in a shipped game.
         *
         * @param ctx   The frame.
         * @param state As for stop().
         */
        void restart(FrameContext& ctx, EditorState& state);

        /**
         * @brief Pause the clock, but not the sounds, while a change of the world waits.
         *
         * Does nothing when the game is paused already.
         *
         * @param ctx The frame.
         */
        void pauseForChange(FrameContext& ctx);

        /**
         * @brief End the pause of pauseForChange(), when the session still runs after the change or the change was dropped.
         *
         * @param ctx The frame.
         */
        void resumeAfterChange(FrameContext& ctx);

        /**
         * @brief Show the editor's view in the running session, or the game's view again.
         *
         * While it is ejected, the game gets no input.
         *
         * @param ejected True for the editor's view.
         */
        void setEjected(bool ejected);

        /**
         * @brief Pause the sounds that the last frame's single tick started.
         *
         * Call it before the editor's ImGui frame.
         *
         * @param ctx The frame.
         */
        void update(FrameContext& ctx);

        /**
         * @brief Whether a session exists, from Play until Stop.
         *
         * The clock does not say so: it is paused in Edit mode too.
         *
         * @return True also while the session is paused.
         */
        bool isPlaying() const { return m_snapshot.hasWorld(); }

        /**
         * @brief Whether the viewport shows the editor's view during the session.
         *
         * @return False outside a session.
         */
        bool isEjected() const { return m_ejected; }

        /**
         * @brief Whether the cursor shows as the game asks: the session plays in the game's view, and the editor's Pause does not hold it.
         *
         * @param clock Holds the editor's Pause (Clock::isPaused).
         * @return False outside a session, while it is ejected and while it is paused.
         */
        bool gameHasCursor(const Clock& clock) const;

    private:
        /**
         * @brief Begin a session: write the editor's settings and the crash copy, capture(), and forget the keys held while editing.
         *
         * The clock is not changed.
         */
        void start(FrameContext& ctx, EditorState& state);

        /// Copy the world, store the marks and put the history aside.
        void capture(FrameContext& ctx, EditorState& state);

        /// Put back the world from before Play, and go back to Edit mode with a clock at normal speed.
        void finish(FrameContext& ctx, EditorState& state);

    private:
        SceneSession& m_world;
        AudioSystem&  m_audio;
        PlaySnapshot  m_snapshot;                 ///< The world from before Play.
        EditorMarks   m_marks;                    ///< What the editor had marked in that world.
        bool          m_ejected         = false;
        bool          m_stepPending     = false;  ///< The sounds of a single tick are not paused yet.
        bool          m_pausedForChange = false;  ///< pauseForChange() has paused the game.
};

} // namespace Vkm::Engine
