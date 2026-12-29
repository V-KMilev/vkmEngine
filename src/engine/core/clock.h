#pragma once

#include <chrono>
#include <cstdint>

#include <glm/glm.hpp>

#include "io/project/tick_rate.h"

namespace Vkm::Engine {

class NetSession;

/**
 * @brief The frame clock: real time, simulation time and the fixed-step accumulator.
 *
 * Four writers stop time, each on its own, so one letting go never lets go of another: the host (setPaused), the game (setGamePaused), a pausing menu (setMenuShown) and the engine while the world waits for its assets or to be seen (setWorldWaiting).
 */
class Clock {
    public:
        Clock() = default;
        ~Clock() = default;

        Clock(const Clock& other) = default;
        Clock& operator=(const Clock& other) = default;

        Clock(Clock && other) = default;
        Clock& operator=(Clock && other) = default;

    public:
        /**
         * @brief Open a frame: measure the real delta, derive the sim delta, fill the accumulator.
         *
         * The first call reports zero. A frame adds at most Config::MAX_FRAME_ACCUMULATOR of sim time, while deltaTime reports the whole frame. A frame stepped while paused lasts the steps asked for it, not the wall time.
         */
        void beginFrame();

        /**
         * @brief Take one fixed step if one is owed, requested steps first.
         *
         * @return False once none is owed.
         */
        bool consumeFixedStep();

        /**
         * @brief Set the simulation rate.
         *
         * Set when a project is read, never per frame.
         *
         * @param ticksPerSecond Clamped to [Config::MIN_TICK_RATE, Config::MAX_TICK_RATE].
         */
        void setTickRate(uint32_t ticksPerSecond) {
            m_fixedStep = 1.0f / static_cast<float>(Config::clampTickRate(ticksPerSecond));
        }

        /**
         * @brief Pause simulation time as the host: the editor's Pause and Edit mode, a test stepping its world.
         *
         * Queued steps still run.
         *
         * @param paused True sets the sim delta to 0.
         */
        void setPaused(bool paused) { m_paused = paused; }

        /**
         * @brief Pause simulation time as the game (GameClock::setPaused), apart from the host's pause.
         *
         * Queued steps still run.
         *
         * @param paused True sets the sim delta to 0.
         */
        void setGamePaused(bool paused) { m_gamePaused = paused; }

        /**
         * @brief Stop simulation time while a menu with UICanvas::pausesGame shows.
         *
         * Queued steps still run.
         *
         * @param shown True sets the sim delta to 0.
         */
        void setMenuShown(bool shown) { m_menuShown = shown; }

        /**
         * @brief Stop simulation time while the world waits for its assets or to be seen (docs/core/frame.md, "The fixed step").
         *
         * No step runs, a queued one included, until the wait ends.
         *
         * Starting a wait empties the accumulator, so its end owes no burst of steps.
         *
         * @param waiting True freezes simulation time.
         */
        void setWorldWaiting(bool waiting);

        /**
         * @brief Set the slow-motion or fast-forward factor.
         *
         * @param scale Negative is clamped to 0.
         */
        void setTimeScale(float scale) { m_timeScale = scale < 0.0f ? 0.0f : scale; }

        /**
         * @brief Set how much faster or slower than wall time the fixed steps run.
         *
         * A networked client keeps the server's command queue from running dry or backing up with it.
         *
         * @param scale Negative is clamped to 0.
         */
        void setPacing(float scale) { m_pacing = scale < 0.0f ? 0.0f : scale; }

        /**
         * @brief Set the host's playback speed, on top of the game's time scale.
         *
         * @param scale Negative is clamped to 0.
         */
        void setHostScale(float scale) { m_hostScale = scale < 0.0f ? 0.0f : scale; }

        /**
         * @brief Queue fixed steps, whatever the play state.
         *
         * @param steps A count of steps, not seconds; non-positive is ignored.
         */
        void requestStep(int steps = 1) {
            if (steps <= 0) return;
            m_pendingSteps += steps;
            m_askedSteps   += steps;
        }

        /**
         * @brief The real seconds this frame.
         *
         * A frame stepped while paused lasts the steps asked for it, also where the world waits and runs them later.
         */
        float deltaTime() const { return m_deltaTime; }

        /// When beginFrame opened this frame.
        std::chrono::steady_clock::time_point frameBegan() const { return m_last; }

        float fixedStep() const { return m_fixedStep; }

        /**
         * @brief The simulated seconds this frame: its scaled time plus the steps asked.
         *
         * A frame the world waits in, for any part of it, lasts the steps it ran.
         *
         * Read after the frame's ticks.
         */
        float simDelta() const {
            return m_waitedThisFrame ? static_cast<float>(m_stepsRun) * m_fixedStep : m_simDelta;
        }

        /**
         * @brief The seconds this clock has simulated so far.
         *
         * In a tick it is the tick's own time, and between ticks, or in one that a client runs again, the moment that this frame falls at. In a network game it is this end's own: what must look alike at every end goes by worldTime().
         */
        double simTime() const {
            const double past = m_ticking ? 0.0 : static_cast<double>(fixedAlpha());
            return (static_cast<double>(m_tick) + past) * static_cast<double>(m_fixedStep);
        }

        /**
         * @brief How far past the last tick this frame falls, 0..1 of a step.
         */
        float fixedAlpha() const { return glm::clamp(ticksToFrame(), 0.0f, 1.0f); }

        /// How many ticks this frame falls past the running one, or past the last between ticks: more than one while others of the frame are still to run.
        float ticksToFrame() const { return m_fixedStep > 0.0f ? m_accumulator / m_fixedStep : 0.0f; }

        /**
         * @brief How far past the last tick this frame draws the world, in seconds.
         *
         * @return Zero while the simulation stands still.
         */
        float secondsPastTick() const { return isSimulationStill() ? 0.0f : fixedAlpha() * m_fixedStep; }

        /**
         * @brief Frames per second, smoothed over about the last half second.
         *
         * @return Zero before the first frame.
         */
        float frameRate() const { return m_smoothedDelta > 0.0f ? 1.0f / m_smoothedDelta : 0.0f; }

        /// Whether the host has paused the game's time (setPaused).
        bool isPaused() const { return m_paused; }

        /// Whether the game has paused its own time (setGamePaused).
        bool isGamePaused() const { return m_gamePaused; }

        /**
         * @brief Whether the world waits for its assets or to be seen.
         *
         * A world the host does not play (isPlayed) never waits.
         */
        bool isWorldWaiting() const { return m_worldWaiting && isPlayed(); }

        /**
         * @brief Whether the game's time stands: paused by the host or the game, behind a pausing menu, or scaled to zero.
         *
         * A step asked still runs.
         *
         * The world's wait (setWorldWaiting) does not count; isSimulationStill says what a frame ran.
         */
        bool isStopped() const { return m_paused || m_gamePaused || m_menuShown || totalScale() <= 0.0f; }

        /**
         * @brief Whether the host plays the world this frame: not paused by it, or a step asked.
         */
        bool isPlayed() const { return !m_paused || m_pendingSteps > 0; }

        /**
         * @brief Whether the world plays this frame: the host plays it or a step of it ran, and it does not wait (setWorldWaiting).
         *
         * The game's own pause, a pausing menu and a time scale of 0 do not count. New behaviors start then, and a sound with playOnStart.
         */
        bool isWorldPlayed() const { return (isPlayed() || m_stepped) && !m_worldWaiting; }

        /**
         * @brief Whether no simulation time passes this frame, so no tick follows.
         */
        bool isSimulationStill() const { return simDelta() <= 0.0f; }

        float timeScale() const { return m_timeScale; }
        float hostScale() const { return m_hostScale; }

        /**
         * @brief The running fixed step, counting from one.
         *
         * @return Zero before the first.
         */
        uint32_t tick() const { return m_tick; }

    private:
        /// Simulated seconds per wall second: the game's, the network's and the host's scales together.
        float totalScale() const { return m_timeScale * m_pacing * m_hostScale; }

    private:
        std::chrono::steady_clock::time_point m_last{};
        bool                                  m_started = false;

        float m_fixedStep = 1.0f / static_cast<float>(Config::DEFAULT_TICK_RATE);

        float m_deltaTime     = 0.0f;
        float m_simDelta      = 0.0f;
        float m_accumulator   = 0.0f;
        float m_smoothedDelta = 0.0f;  ///< m_deltaTime through a half-second lag.

        bool  m_paused          = false;
        bool  m_gamePaused      = false;
        bool  m_stepped         = false;  ///< Paused, with steps to run in this frame.
        bool  m_worldWaiting    = false;
        bool  m_waitedThisFrame = false;  ///< The world waited for some part of this frame.
        bool  m_menuShown       = false;
        bool  m_ticking         = false;  ///< A step runs: from the consumeFixedStep() that gave it to the next call.
        int   m_pendingSteps    = 0;
        int   m_askedSteps      = 0;      ///< Those of them asked since the last beginFrame.
        int   m_stepsRun        = 0;      ///< Steps handed out this frame.
        float m_timeScale       = 1.0f;
        float m_pacing          = 1.0f;
        float m_hostScale       = 1.0f;

        uint32_t m_tick = 0;
};

/**
 * @brief The authority's simulated time at @p clock's moment (NetSession::worldTime).
 *
 * @param net   The session, which knows whose time it is.
 * @param clock The engine's clock.
 * @return Seconds of the authority's simulated time.
 */
double worldTime(const NetSession& net, const Clock& clock);

} // namespace Vkm::Engine
