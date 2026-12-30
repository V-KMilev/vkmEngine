#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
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
        /**
         * @brief The most spans it holds unread; one started past them loses the oldest.
         *
         * 0 where it times nothing.
         */
        virtual uint32_t slots() const = 0;

        /**
         * @brief Start a span over the commands issued from now.
         *
         * @return Its number, counting from 0.
         */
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
struct FrameJob {
    /// What the job's next piece is.
    struct Piece {
        uint8_t  meter = 0;      ///< The meter its units count in, below FrameWork::METERS.
        uint64_t least = 1;      ///< The units of its smallest piece, which it cannot split; one at least.
        bool     gpu   = false;  ///< Whether it gives the GPU work, which is then timed too.
    };

    /**
     * @brief Makes a job of two methods of @p owner.
     *
     * @param owner  Outlives the job, and so the lane it is added to.
     * @param nextOf Becomes next.
     * @param runOf  Becomes run.
     */
    template <typename Owner>
    FrameJob(Owner& owner, std::optional<Piece> (Owner::*nextOf)(), uint64_t (Owner::*runOf)(uint64_t most))
        : next([&owner, nextOf] { return (owner.*nextOf)(); })
        , run([&owner, runOf](uint64_t most) { return (owner.*runOf)(most); })
    {}

    std::function<std::optional<Piece>()> next;  ///< Names the next piece and does none of it; none while the job has nothing to do.
    std::function<uint64_t(uint64_t)>     run;   ///< Does the piece that next named, in at most the units it is given, which are the piece's least at the fewest. Returns the units done; 0 ends the job's turn this frame.
};

/**
 * @brief The jobs one place in the frame runs, in priority order, and what FrameWork learned of each.
 *
 * A lane whose jobs give the GPU work is made with a GpuTimer of its own, as it reads every span the timer answers. One made with none, or with one that times nothing, counts the CPU alone.
 */
class FrameLane {
    public:
        explicit FrameLane(GpuTimer* timer = nullptr);
        ~FrameLane();

        FrameLane(const FrameLane& other) = delete;
        FrameLane& operator=(const FrameLane& other) = delete;

        FrameLane(FrameLane && other) = delete;
        FrameLane& operator=(FrameLane && other) = delete;

    public:
        /**
         * @brief Add a job, which runs after every job of a lower priority and takes turns with those of its own.
         *
         * Add every job before the lane first runs: a span awaiting its time names its job by place, which an add moves.
         *
         * @param job      Two methods of the owner, as `{*this, &Owner::nextPiece, &Owner::runPiece}`.
         * @param priority Lower runs first.
         * @param name     What the profiler and the frame report call it; a literal, as the profiler keeps the pointer.
         */
        void add(FrameJob job, uint8_t priority, const char* name);

    private:
        friend class FrameWork;

        struct Meter;
        struct Slot;
        struct Record;

        /// Push @p record, forgetting the oldest when full.
        void push(const Record& record);

        /// Forget the oldest record of those held.
        void dropOldest();

    private:
        GpuTimer*             m_timer  = nullptr;  ///< Null where made with none, or with one that times nothing.
        std::vector<Slot>     m_slots;             ///< By priority, those of one in the order added.
        std::vector<uint32_t> m_turns;             ///< Per run of one priority in m_slots, which of its jobs goes first next.
        std::vector<Record>   m_records;           ///< A ring of as many records as the timer holds spans, the oldest at m_oldest.
        size_t                m_oldest = 0;
        size_t                m_held   = 0;        ///< How many of m_records are kept.
};

} // namespace Vkm::Engine
