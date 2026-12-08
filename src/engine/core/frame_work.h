#pragma once

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief The GPU's clock as FrameWork reads it: spans of the command stream, each answered a few frames later, never waited on.
 *
 * One span is open at a time. read() answers them in the order they started; a number it skips is a span lost. A timer over a driver whose timer has no bits holds no slots, and a lane made with it counts the CPU alone.
 */
class GpuTimer {
    public:
        /// A span's time.
        struct Timed {
            uint64_t span    = 0;    ///< As start() answered it.
            double   seconds = 0.0;  ///< The GPU's time from its start to its stop.
        };

        GpuTimer() = default;
        virtual ~GpuTimer() = default;

        GpuTimer(const GpuTimer& other) = delete;
        GpuTimer& operator=(const GpuTimer& other) = delete;

        GpuTimer(GpuTimer && other) = delete;
        GpuTimer& operator=(GpuTimer && other) = delete;

    public:
        /// The most spans it holds unread; one started past them loses the oldest. 0 where it times nothing.
        virtual uint32_t slots() const = 0;

        /// Start a span over the commands issued from now. Returns its number, counting from 0.
        virtual uint64_t start() = 0;

        /// Stop the open span.
        virtual void stop() = 0;

        /// The oldest span stopped and not yet read, once the GPU has done it.
        virtual std::optional<Timed> read() = 0;
};

/**
 * @brief One kind of work no frame waits on, done in pieces as FrameWork asks: uploads, a bake's steps, a terrain's chunks.
 *
 * A piece counts units of one of the job's meters. A meter is a kind of piece whose pieces cost alike besides their units, and whose units cost alike.
 */
class FrameJob {
    public:
        /// What the job's next piece is.
        struct Piece {
            uint8_t  meter = 0;      ///< The meter its units count in, below FrameWork::METERS.
            uint64_t least = 1;      ///< The units of its smallest piece, which it cannot split; one at least.
            bool     gpu   = false;  ///< Whether it gives the GPU work, which is then timed too.
        };

        FrameJob() = default;
        virtual ~FrameJob() = default;

        FrameJob(const FrameJob& other) = delete;
        FrameJob& operator=(const FrameJob& other) = delete;

        FrameJob(FrameJob && other) = delete;
        FrameJob& operator=(FrameJob && other) = delete;

    public:
        /// The next piece; none while it has nothing to do.
        virtual std::optional<Piece> next() = 0;

        /**
         * @brief Do the piece next() named.
         *
         * @param most The units it may do, next()'s least at the fewest.
         * @return The units done, at most @p most. 0 ends its turn this frame.
         */
        virtual uint64_t run(uint64_t most) = 0;
};

/**
 * @brief Runs the work no frame waits on under one budget a frame, which every lane run that frame shares.
 *
 * In play the work takes PLAY_SHARE of the refresh of the CPU, and as much of the GPU. Under the loading cover or the splash it runs until COVER_SHARE of the refresh after the frame began. Each meter's costs are learned from what its pieces took, and each piece takes what fits the time left (docs/core/work-ahead-of-need.md, "A job's turn", has the rules where the fits cannot size a piece).
 */
class FrameWork {
    public:
        using TimePoint = std::chrono::steady_clock::time_point;
        /// The steady clock, or a test's.
        using Now = TimePoint (*)();

        static constexpr float    DEFAULT_REFRESH = 1.0f / 60.0f;  ///< Seconds; the refresh taken where the display names none, a 60 Hz display's.
        static constexpr float    PLAY_SHARE      = 1.0f / 16.0f;  ///< What the work may take of a frame in play, of the CPU and of the GPU each, as a share of the refresh.
        static constexpr float    COVER_SHARE     = 3.0f / 4.0f;   ///< When a covered frame's work ends, as a share of the refresh after the frame began. The rest is for the cover's draw and the present.
        static constexpr uint32_t PROGRESS_FRAMES = 4;             ///< Frames a meter's pieces may be refused before one runs whatever it costs.
        static constexpr double   FALL            = 1.0 / 8.0;     ///< How much less a measure counts for each later one, and how far from its fit a measure may be and still count as one (Lane::Fit::learn()).
        static constexpr double   APART           = FALL * FALL;   ///< How much a fit's measures must differ in size to tell a piece's cost from its units'.
        static constexpr double   OVERRUN         = 4.0;           ///< How many times the time left, or a usual piece's time, a piece may take where its fit is wrong about its units' cost.
        static constexpr size_t   METERS          = 16;            ///< The most meters a job has.
        static constexpr size_t   JOBS            = 16;            ///< The most jobs a lane holds.

        /// What a job spent in a frame: the CPU's time measured, the GPU's as estimated.
        struct Spend {
            double   cpu   = 0.0;  ///< Seconds.
            double   gpu   = 0.0;  ///< Seconds.
            uint64_t units = 0;    ///< Of all its meters together.
        };

        /// A job's spend, for the frame report and the profiler; never a check.
        struct Report {
            const char* name = "";  ///< As its lane was given it.
            Spend       worst;      ///< The most of each in a turn since forgetWorst().
        };

        /**
         * @brief The jobs one place in the frame runs, in priority order, and what FrameWork learned of each.
         *
         * A lane whose jobs give the GPU work is made with a GpuTimer of its own, as it reads every span the timer answers. One made with none, or with one that times nothing, counts the CPU alone.
         */
        class Lane {
            public:
                explicit Lane(GpuTimer* timer = nullptr);
                ~Lane() = default;

                Lane(const Lane& other) = delete;
                Lane& operator=(const Lane& other) = delete;

                Lane(Lane && other) = delete;
                Lane& operator=(Lane && other) = delete;

            public:
                /**
                 * @brief Add a job, which runs after every job of a lower priority and takes turns with those of its own.
                 *
                 * Add every job before the lane first runs: a span awaiting its time names its job by place, which an add moves.
                 *
                 * @param job      Outlives the lane.
                 * @param priority Lower runs first.
                 * @param name     What the profiler and the frame report call it; a literal, as the profiler keeps the pointer.
                 */
                void add(FrameJob& job, uint8_t priority, const char* name);

            private:
                friend class FrameWork;

                /**
                 * @brief What a meter's pieces cost: the seconds of a piece besides its units, and the seconds of a unit.
                 *
                 * Both are least-squares fits to the measures, neither below zero. A measure is a run of k pieces of u units that took s seconds; each counts less as later ones come.
                 */
                struct Fit {
                    double pp    = 0.0;    ///< The sum of k*k; zero until it has a measure.
                    double pu    = 0.0;    ///< Of k*u.
                    double uu    = 0.0;    ///< Of u*u.
                    double ps    = 0.0;    ///< Of k*s.
                    double us    = 0.0;    ///< Of u*s.
                    double fixed = 0.0;    ///< The seconds of a piece besides its units.
                    double unit  = 0.0;    ///< The seconds of a unit, mostPerUnit() at the most.
                    bool   apart = false;  ///< Whether its measures differ enough in size (APART) to tell the two costs apart. Until then the whole cost is taken for the units'.

                    bool known() const { return pp > 0.0; }

                    /// The units of its measures' pieces on average, the newest counting most.
                    uint64_t usual() const;

                    /// The seconds they took on average.
                    double usualCost() const { return ps / pp; }

                    /// The seconds of a unit if a piece cost nothing besides its units: no unit costs more.
                    double mostPerUnit() const { return us / uu; }

                    /// The seconds @p pieces of @p units in all take, as fitted.
                    double cost(double pieces, double units) const { return fixed * pieces + unit * units; }

                    /**
                     * @brief The seconds a piece of @p units is charged: its cost, and no less than what the fit may be wrong by.
                     *
                     * That is usualCost() while the fit cannot tell the two costs apart, else an OVERRUN-th of the units' cost at mostPerUnit().
                     */
                    double charge(double units) const;

                    /// Learn of a measure of @p seconds over @p pieces of @p units in all. Those before it count FALL less, once for each FALL the measure is off the fit, and once at the least.
                    void learn(double seconds, uint64_t pieces, uint64_t units);
                };

                struct Meter {
                    Fit      cpu;
                    Fit      gpu;
                    uint32_t waited  = 0;  ///< Frames with a piece of it refused since it last ran one.
                    uint64_t refused = 0;  ///< The last of them (FrameWork::m_frame).
                };

                struct Slot {
                    FrameJob*                  job      = nullptr;
                    uint8_t                    priority = 0;
                    const char*                name     = "";
                    std::array<Meter, METERS>  meters   = {};
                };

                /// A GPU span awaiting its time.
                struct Record {
                    uint64_t span   = 0;
                    uint32_t slot   = 0;
                    uint8_t  meter  = 0;
                    uint64_t pieces = 0;
                    uint64_t units  = 0;
                };

                /// Push @p record, forgetting the oldest when full.
                void push(const Record& record);

            private:
                GpuTimer*             m_timer  = nullptr;  ///< Null where made with none, or with one that times nothing.
                std::vector<Slot>     m_slots;             ///< By priority, those of one in the order added.
                std::vector<uint32_t> m_turns;             ///< Per run of one priority in m_slots, which of its jobs goes first next.
                std::vector<Record>   m_records;           ///< A ring of as many records as the timer holds spans, the oldest at m_oldest.
                size_t                m_oldest = 0;
                size_t                m_held   = 0;        ///< How many of m_records are kept.
        };

        explicit FrameWork(Now now = &std::chrono::steady_clock::now);
        ~FrameWork() = default;

        FrameWork(const FrameWork& other) = delete;
        FrameWork& operator=(const FrameWork& other) = delete;

        FrameWork(FrameWork && other) = delete;
        FrameWork& operator=(FrameWork && other) = delete;

    public:
        /**
         * @brief Begin a frame's budget, before any lane runs.
         *
         * @param began          When the frame began (Clock::frameBegan()).
         * @param refreshSeconds The display's refresh interval; 0 takes DEFAULT_REFRESH.
         * @param covered        Whether the loading cover or the splash hides the whole frame (SceneChange::covered()).
         */
        void beginFrame(TimePoint began, float refreshSeconds, bool covered);

        /// Run @p lane's jobs against what is left of the frame's budget.
        void run(Lane& lane);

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
        /// A run of one meter's pieces in a job's turn, measured as one: by the clock, and by the lane's GpuTimer where it is the meter's first in the turn.
        struct Span {
            uint8_t  meter  = 0;
            bool     gpu    = false;  ///< Whether the lane's timer has it open.
            uint64_t pieces = 0;      ///< Those the CPU's fit learns of: all but a meter's first, which it learns of alone.
            uint64_t units  = 0;
            double   cpu    = 0.0;    ///< Seconds.
        };

        /// The CPU's seconds left of the frame's budget; 0 once it is spent.
        double cpuLeft() const;

        /// The GPU's seconds left of the frame's budget, as estimated; 0 once it is spent.
        double gpuLeft() const;

        /// Read the GPU's times of @p lane's spans that are done, and learn from them.
        void collect(Lane& lane);

        /// Run @p slot's turn: its pieces while they fit.
        void turn(Lane& lane, uint32_t slot);

        /**
         * @brief Open a run of @p piece's meter in @p slot's turn, timed by the lane's GpuTimer where it gives the GPU work and is the meter's first run in the turn.
         *
         * @param timed The meters the turn timed; @p piece's is added when timed.
         */
        Span open(Lane& lane, uint32_t slot, const FrameJob::Piece& piece, std::bitset<METERS>& timed);

        /**
         * @brief Run one piece of @p slot's job and count what it spent.
         *
         * A piece that did nothing spent its time, but is no part of what its meter costs.
         *
         * @param span  The run it is part of.
         * @param spend The job's spend this turn.
         * @return The units done.
         */
        uint64_t step(Lane& lane, Lane::Slot& slot, const FrameJob::Piece& piece, uint64_t most, Span& span, Spend& spend);

        /// End @p span: the CPU's fit learns of it, and the GPU's span stops.
        void close(Lane& lane, Lane::Slot& slot, std::optional<Span>& span);

        /**
         * @brief The units a piece may take now, by the CPU's budget left and, for a piece that gives the GPU work, the GPU's.
         *
         * @param meter The piece's.
         * @param piece What it is.
         * @return 0 when it may not run, else its least at the fewest.
         */
        uint64_t allowance(const Lane::Meter& meter, const FrameJob::Piece& piece) const;

        /**
         * @brief The units a piece may take of @p left seconds by @p fit.
         *
         * A piece takes the units @p left holds past its cost besides them, capped by OVERRUN and, while the fit cannot tell the costs apart, kept near the usual size. One that @p must run takes units for more time: under the cover, for its cost besides its units; in play, for all of @p left where that cost passes it.
         *
         * @param must Whether the piece runs whatever it costs: the first piece of this budget, or its meter waited PROGRESS_FRAMES frames.
         * @return 0 when it may not run, else @p least at the fewest.
         */
        uint64_t fitting(double left, const Lane::Fit& fit, uint64_t least, bool must) const;

        /// @p name's report, made at its first turn.
        Report& reportOf(const char* name);

    private:
        Now       m_now;
        TimePoint m_until;             ///< A covered frame's end; the end of time in play.
        double    m_play     = 0.0;    ///< PLAY_SHARE of the refresh, in seconds: the CPU's budget in play, and its least under the cover.
        double    m_share    = 0.0;    ///< The frame's share of the refresh, in seconds: the GPU's budget.
        uint64_t  m_frame    = 0;      ///< The frame's number; a lane may run many times in a frame.
        uint64_t  m_wanted   = 0;      ///< The last frame in which a job had a piece to run.
        double    m_cpuSpent = 0.0;
        double    m_gpuSpent = 0.0;    ///< As estimated.
        bool      m_covered  = false;

        std::vector<Report> m_report;
};

} // namespace Vkm::Engine
