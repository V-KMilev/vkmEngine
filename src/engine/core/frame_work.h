#pragma once

#include <bitset>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/frame_job.h"

namespace Vkm::Engine {

/**
 * @brief Runs the work no frame waits on under one budget a frame, which every lane run that frame shares.
 *
 * In play the work takes PLAY_SHARE of a frame of the CPU, and as much of the GPU. Under the loading cover or the splash it runs until COVER_SHARE of the refresh after the frame began. Each meter's costs are learned from what its pieces took, and each piece takes what fits the time left (docs/core/work-ahead-of-need.md, "A job's turn").
 */
class FrameWork {
    public:
        using TimePoint = std::chrono::steady_clock::time_point;
        /// The steady clock, or a test's.
        using Now = TimePoint (*)();

        static constexpr float    DEFAULT_REFRESH = 1.0f / 60.0f;  ///< Seconds; the refresh taken where the display names none, a 60 Hz display's.
        static constexpr float    PLAY_SHARE      = 1.0f / 16.0f;  ///< What the work may take of a frame in play, of the CPU and of the GPU each, as a share of how long one lasts.
        static constexpr float    COVER_SHARE     = 3.0f / 4.0f;   ///< When a covered frame's work ends, as a share of the refresh after the frame began. The rest is for the cover's draw and the present.
        static constexpr uint32_t PROGRESS_FRAMES = 4;             ///< Frames a meter's pieces may be refused before one runs whatever it costs.
        static constexpr size_t   METERS          = 16;            ///< The most meters a job has.
        static constexpr size_t   JOBS            = 16;            ///< The most jobs a lane holds.

        /// What a job did in a turn: the CPU's time measured, the GPU's as charged.
        struct Spend {
            double   cpu        = 0.0;  ///< Seconds.
            double   gpuCharged = 0.0;  ///< Seconds: an estimate from what its pieces took before.
            uint64_t units      = 0;    ///< Of all its meters together.
        };

        /// A job's spend, for the frame report and the profiler; never a check.
        struct Report {
            const char* name     = "";   ///< As its lane was given it.
            Spend       worst;           ///< The most of each in a turn since forgetWorst().
            double      gpuTimed = 0.0;  ///< Seconds: the most one of its GPU spans took, as its lane's timer measured it, since forgetWorst().
        };

        explicit FrameWork(Now now = &std::chrono::steady_clock::now);
        ~FrameWork() = default;

        FrameWork(const FrameWork& other) = delete;
        FrameWork& operator=(const FrameWork& other) = delete;

        FrameWork(FrameWork && other) = delete;
        FrameWork& operator=(FrameWork && other) = delete;

    public:
        /**
         * @brief Begin a frame's budget, once a frame before any lane runs: a frame that is never begun leaves the last one's budget spent.
         *
         * Begun again in the same frame, the lanes still to run get a budget of their own. Do so only while rests() is true, or the work that a lane had before is forgotten.
         *
         * @param began        When the frame began (Clock::frameBegan()).
         * @param frameSeconds How long a frame lasts: the display's refresh, or in play the last frame where that was shorter; 0 takes DEFAULT_REFRESH.
         * @param covered      Whether the loading cover or the splash hides the whole frame (SceneChange::covered()).
         */
        void beginFrame(TimePoint began, float frameSeconds, bool covered);

        /// Run @p lane's jobs against what is left of the frame's budget.
        void run(FrameLane& lane);

        /// Whether the frame is covered, so its work runs until until().
        bool covered() const { return m_covered; }

        /// Whether no job that has had a turn in this frame had a piece to run.
        bool rests() const { return m_wanted != m_frame; }

        /// The seconds the frame's work may take in all.
        double share() const { return m_share; }

        /// When a covered frame's work ends: COVER_SHARE of the refresh after the frame began.
        TimePoint until() const { return m_until; }

        /// What each job that has had a turn spent, by name.
        const std::vector<Report>& report() const { return m_report; }

        /// Start every job's worst spend again.
        void forgetWorst();

    private:
        /// A run of one meter's pieces in a job's turn, timed by the lane's GpuTimer where it is the meter's first in the turn.
        struct Span {
            uint8_t meter = 0;
            bool    gpu   = false;  ///< Whether the lane's timer has it open.
        };

        /// The CPU's seconds left of the frame's budget; 0 once it is spent.
        double cpuLeft() const;

        /// The GPU's seconds left of the frame's budget, as estimated; 0 once it is spent.
        double gpuLeft() const;

        /// Read the GPU's times of @p lane's spans that are done, and learn from them.
        void collect(FrameLane& lane);

        /// Run @p slot's turn: its pieces while they fit.
        void turn(FrameLane& lane, uint32_t slot);

        /**
         * @brief Open a run of @p piece's meter in @p slot's turn, timed by the lane's GpuTimer where it gives the GPU work and is the meter's first run in the turn.
         *
         * @param timed The meters the turn timed; @p piece's is added when timed.
         */
        Span open(FrameLane& lane, uint32_t slot, const FrameJob::Piece& piece, std::bitset<METERS>& timed);

        /**
         * @brief Run one piece of @p slot's job and count what it spent.
         *
         * A piece that did nothing spent its time, but is no part of what its meter costs.
         *
         * @param span  The run it is part of.
         * @param spend The job's spend this turn.
         * @return The units done.
         */
        uint64_t step(FrameLane& lane, FrameLane::Slot& slot, const FrameJob::Piece& piece, uint64_t most, Span& span, Spend& spend);

        /// End @p span: the GPU's span stops.
        void close(FrameLane& lane, std::optional<Span>& span);

        /**
         * @brief The units a piece may take now, by the CPU's budget left and, for a piece that gives the GPU work, the GPU's.
         *
         * @param meter The piece's.
         * @param piece What it is.
         * @return 0 when it may not run, else its least at the fewest.
         */
        uint64_t allowance(const FrameLane::Meter& meter, const FrameJob::Piece& piece) const;

        /// @p name's report, made at its first turn.
        Report& reportOf(const char* name);

    private:
        Now       m_now;
        TimePoint m_until;             ///< A covered frame's end; the end of time in play.
        double    m_play     = 0.0;    ///< PLAY_SHARE of the frame, in seconds: the CPU's budget in play, and its least under the cover.
        double    m_share    = 0.0;    ///< The work's share of the frame, in seconds: the GPU's budget.
        uint64_t  m_frame    = 0;      ///< The frame's number; a lane may run many times in a frame.
        uint64_t  m_wanted   = 0;      ///< The last frame in which a job had a piece to run.
        double    m_cpuSpent = 0.0;
        double    m_gpuSpent = 0.0;    ///< As estimated.
        bool      m_covered  = false;

        std::vector<Report> m_report;
};

} // namespace Vkm::Engine
