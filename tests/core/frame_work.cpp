// FrameWork on a test clock and GPU: the frame's deadline, the estimates it learns, the order it runs jobs in, and that none starves.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/frame_work.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

FrameWork::TimePoint g_now;

FrameWork::TimePoint now() { return g_now; }

void pass(double seconds) {
    g_now += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
}

double since(FrameWork::TimePoint from) { return std::chrono::duration<double>(g_now - from).count(); }

constexpr float  REFRESH = 1.0f / 60.0f;
constexpr double SHARE   = double(FrameWork::PLAY_SHARE) * double(REFRESH);
constexpr double COVER   = double(FrameWork::COVER_SHARE) * double(REFRESH);

class Timer final : public GpuTimer {
    public:
        explicit Timer(uint32_t slots = 1024) : m_slots(slots) {}
        ~Timer() override = default;

        Timer(const Timer& other) = delete;
        Timer& operator=(const Timer& other) = delete;

        Timer(Timer && other) = delete;
        Timer& operator=(Timer && other) = delete;

        uint32_t slots() const override { return m_slots; }

        uint64_t start() override {
            if (m_slots > 0 && m_spans.size() == m_slots) m_spans.pop_front();
            if (m_slots > 0) m_spans.push_back({m_started, m_fixed});
            m_open = m_slots > 0;
            return m_started++;
        }

        void stop() override { m_open = false; }

        std::optional<Timed> read() override {
            if (m_done == 0) return std::nullopt;
            --m_done;
            const Timed timed = m_spans.front();
            m_spans.pop_front();
            return timed;
        }

        void fixed(double seconds) { m_fixed = seconds; }

        void spend(double seconds) {
            if (m_open) m_spans.back().seconds += seconds;
        }

        void land() { m_done = m_spans.size() - (m_open ? 1 : 0); }

        void lose() { m_spans.pop_front(); }

        uint64_t started() const { return m_started; }

    private:
        uint32_t          m_slots;  // One started past them, unread, loses the oldest.
        std::deque<Timed> m_spans;
        uint64_t          m_started = 0;
        size_t            m_done    = 0;
        double            m_fixed   = 0.0;
        bool              m_open    = false;
};

struct Shape {
    double   cpu      = 0.0;
    double   gpu      = 0.0;
    uint64_t left     = UINT64_MAX;
    uint64_t piece    = 1;
    uint64_t least    = 1;
    double   cpuPiece = 0.0;
    double   gpuPiece = 0.0;
    double   cpuFirst = 0.0;
};

class Work final : public FrameJob {
    public:
        Work(const char* name, const Shape& shape, Timer* timer = nullptr)
            : m_name(name)
            , m_shape(shape)
            , m_timer(timer)
        {}

        ~Work() override = default;

        Work(const Work& other) = delete;
        Work& operator=(const Work& other) = delete;

        Work(Work && other) = delete;
        Work& operator=(Work && other) = delete;

        std::optional<Piece> next() override {
            if (m_shape.left == 0) return std::nullopt;
            return Piece{0, m_shape.least, m_timer != nullptr};
        }

        uint64_t run(uint64_t most) override {
            const uint64_t units = std::min({most, m_shape.piece, m_shape.left});
            for (const uint64_t at : m_stalls) {
                if (m_timer && at >= m_done && at < m_done + units) m_timer->spend(m_stall);
            }
            m_shape.left -= units;
            m_done       += units;
            m_largest     = std::max(m_largest, units);
            pass(m_shape.cpuPiece + m_shape.cpu * double(units) + (m_pieces == 0 ? m_shape.cpuFirst : 0.0));
            const double varied = m_factors.empty() ? 1.0 : m_factors[m_pieces % m_factors.size()];
            if (m_timer) m_timer->spend(varied * m_shape.gpuPiece + m_shape.gpu * double(units));
            ++m_pieces;
            if (m_log) m_log->push_back(m_name);
            return units;
        }

        void give(uint64_t units) { m_shape.left = units; }

        void costGpu(double seconds) { m_shape.gpu = seconds; }

        void costCpu(double seconds) { m_shape.cpu = seconds; }

        void costPiece(double seconds) { m_shape.cpuPiece = seconds; }

        void stallAt(std::vector<uint64_t> at, double seconds) {
            m_stalls = std::move(at);
            m_stall  = seconds;
        }

        void vary(std::vector<double> factors) { m_factors = std::move(factors); }

        void setLeast(uint64_t units) { m_shape.least = units; }

        void setMost(uint64_t units) { m_shape.piece = units; }

        void logTo(std::vector<std::string>& log) { m_log = &log; }

        uint64_t done() const { return m_done; }

        uint64_t largest() const { return m_largest; }

        uint64_t pieces() const { return m_pieces; }

    private:
        const char*               m_name;
        Shape                     m_shape;
        Timer*                    m_timer;
        std::vector<uint64_t>     m_stalls;
        std::vector<double>       m_factors;
        double                    m_stall   = 0.0;
        std::vector<std::string>* m_log     = nullptr;
        uint64_t                  m_done    = 0;
        uint64_t                  m_largest = 0;
        uint64_t                  m_pieces  = 0;
};

uint64_t frame(FrameWork& work, FrameWork::Lane& lane, Work& job, bool covered = false) {
    const uint64_t before = job.done();
    work.beginFrame(g_now, REFRESH, covered);
    work.run(lane);
    return job.done() - before;
}

} // namespace

TEST("in play the work takes a sixteenth of the refresh of the CPU, every lane of the frame together") {
    FrameWork work(&now);
    FrameWork::Lane first;
    FrameWork::Lane second;
    Work some("some", {100e-6, 0.0, 6});
    Work rest("rest", {100e-6});
    first.add(some, 0, "some");
    second.add(rest, 0, "rest");

    const FrameWork::TimePoint began = g_now;
    work.beginFrame(began, REFRESH, false);
    work.run(first);
    work.run(second);
    CHECK(some.done() == 6u);
    CHECK(rest.done() == 4u);
    CHECK(since(began) <= SHARE);
    CHECK(since(began) > SHARE - 100e-6);

    // A display that names no refresh is taken as 60 Hz.
    const uint64_t before = rest.done();
    work.beginFrame(g_now, 0.0f, false);
    work.run(second);
    CHECK(rest.done() - before == 10u);

    // One at 120 Hz gives it half as much.
    const uint64_t faster = rest.done();
    work.beginFrame(g_now, REFRESH / 2.0f, false);
    work.run(second);
    CHECK(rest.done() - faster == 5u);
}

TEST("under the cover the work runs until three quarters of the refresh after the frame began, whatever the frame did before, and a frame that leaves less than one in play gives gets as much as that") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {100e-6});
    lane.add(job, 0, "job");

    // The frame did some of its own before its work began, and more before its lane runs.
    const FrameWork::TimePoint began = g_now;
    pass(1e-3);
    work.beginFrame(began, REFRESH, true);
    CHECK(work.covered());
    pass(1e-3);
    work.run(lane);
    const double until = std::chrono::duration<double>(work.until() - began).count();
    CHECK_NEAR(until, double(FrameWork::COVER_SHARE) * double(REFRESH), 1e-6);
    CHECK(since(began) <= until + 1e-9);
    CHECK(since(began) > until - 100e-6);

    // A frame whose own work ends near the end, or past it.
    for (const double own : {COVER - 0.5 * SHARE, 1.1 * COVER}) {
        const uint64_t done = job.done();
        work.beginFrame(g_now, REFRESH, true);
        pass(own);
        work.run(lane);
        CHECK(job.done() - done == static_cast<uint64_t>(SHARE / 100e-6));
    }

    // A display at 120 Hz ends it in half the time.
    const FrameWork::TimePoint faster = g_now;
    work.beginFrame(faster, REFRESH / 2.0f, true);
    CHECK_NEAR(std::chrono::duration<double>(work.until() - faster).count(), until / 2.0, 1e-6);
}

TEST("a GPU job with no measure takes one smallest piece a frame, as the frame's first GPU work, then as many as its measured cost fits") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-6, 10e-6, UINT64_MAX, 1000, 2}, &timer);
    lane.add(job, 0, "job");

    CHECK(frame(work, lane, job) == 2u);
    // Its first span is not back yet: still one smallest piece.
    CHECK(frame(work, lane, job) == 2u);

    timer.land();
    const uint64_t fit = static_cast<uint64_t>(SHARE / 10e-6);
    CHECK(frame(work, lane, job) == fit);

    // Another job of unknown cost waits for a frame whose GPU nothing took yet.
    Timer other;
    Work fresh("fresh", {1e-6, 10e-6}, &other);
    FrameWork::Lane after(&other);
    after.add(fresh, 0, "fresh");
    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    work.run(after);
    CHECK(fresh.done() == 0u);
    work.beginFrame(g_now, REFRESH, false);
    work.run(after);
    CHECK(fresh.done() == 1u);
}

TEST("in play a piece of a meter the GPU has not measured is the frame's last GPU work, but under the cover the meters measured go on after it, and a meter not measured whose turn comes after measured work waits") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work fresh("fresh", {1e-6, 10e-6, 0, 1000}, &timer);
    Work known("known", {1e-6, 10e-6, UINT64_MAX, 1000}, &timer);
    Work later("later", {1e-6, 10e-6, 0, 1000}, &timer);
    lane.add(fresh, 0, "fresh");
    lane.add(known, 1, "known");
    lane.add(later, 2, "later");

    // `known` measured first, alone.
    frame(work, lane, known);
    timer.land();
    REQUIRE(frame(work, lane, known) == static_cast<uint64_t>(SHARE / 10e-6));

    // In play `fresh` takes a smallest piece, and the GPU nothing more.
    fresh.give(10);
    CHECK(frame(work, lane, known) == 0u);
    CHECK(fresh.done() == 1u);

    // Under the cover, its span not back yet: it takes the rest in smallest pieces, `known` takes its units after it, and `later` waits.
    later.give(10);
    CHECK(frame(work, lane, known, true) > 0u);
    CHECK(fresh.done() == 10u);
    CHECK(later.done() == 0u);
}

TEST("under the cover each meter the GPU has not measured runs its work in smallest pieces in the one frame, and in play one piece of the first of them alone") {
    for (const bool covered : {false, true}) {
        FrameWork work(&now);
        Timer timer;
        FrameWork::Lane lane(&timer);
        Work first("first", {1e-6, 10e-6, 10, 1000}, &timer);
        Work second("second", {1e-6, 10e-6, 10, 1000}, &timer);
        lane.add(first, 0, "first");
        lane.add(second, 1, "second");

        frame(work, lane, first, covered);
        CHECK(first.done() == (covered ? 10u : 1u));
        CHECK(first.largest() == 1u);
        CHECK(second.done() == (covered ? 10u : 0u));
    }
}

TEST("under the cover work the GPU has not measured ends with the frame's, however much of it there is") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work endless("endless", {1e-3, 10e-6}, &timer);
    lane.add(endless, 0, "endless");

    const FrameWork::TimePoint began = g_now;
    frame(work, lane, endless, true);
    CHECK(endless.largest() == 1u);
    CHECK(since(began) < double(FrameWork::COVER_SHARE) * double(REFRESH) + 1e-3);
}

TEST("a GPU piece of a meter not measured that did nothing gives the GPU no work: the meters measured after it go on") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);

    // Names a GPU piece whenever asked, and does none of it.
    class Stuck final : public FrameJob {
        public:
            Stuck() = default;
            ~Stuck() override = default;

            Stuck(const Stuck& other) = delete;
            Stuck& operator=(const Stuck& other) = delete;

            Stuck(Stuck && other) = delete;
            Stuck& operator=(Stuck && other) = delete;

            std::optional<Piece> next() override {
                if (!stuck) return std::nullopt;
                return Piece{0, 1, true};
            }

            uint64_t run(uint64_t) override { return 0; }

            bool stuck = false;
    };
    Stuck stuck;
    Work known("known", {1e-6, 10e-6, UINT64_MAX, 1000}, &timer);
    lane.add(stuck, 0, "stuck");
    lane.add(known, 1, "known");

    frame(work, lane, known);
    timer.land();
    REQUIRE(frame(work, lane, known) == static_cast<uint64_t>(SHARE / 10e-6));
    stuck.stuck = true;
    timer.land();
    CHECK(frame(work, lane, known) == static_cast<uint64_t>(SHARE / 10e-6));
}

TEST("a GPU span whose time is no number of seconds teaches its meter nothing") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-6, 10e-6, UINT64_MAX, 1000}, &timer);
    lane.add(job, 0, "job");

    frame(work, lane, job);
    timer.land();
    const uint64_t fit = static_cast<uint64_t>(SHARE / 10e-6);
    REQUIRE(frame(work, lane, job) == fit);
    for (const double nonsense : {std::nan(""), std::numeric_limits<double>::infinity(), -1.0}) {
        job.costGpu(nonsense);
        timer.land();
        frame(work, lane, job);
        job.costGpu(10e-6);
        timer.land();
        CHECK(frame(work, lane, job) == fit);
    }
}

TEST("a GPU estimate follows a cost that doubles or halves in a few frames, a span far from it moves it most of the way, and spans alike that are near it an eighth") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-6, 10e-6, UINT64_MAX, 1000}, &timer);
    lane.add(job, 0, "job");

    const auto turn = [&] {
        timer.land();
        return frame(work, lane, job);
    };
    const auto isNear = [](uint64_t units, double seconds) { return std::abs(double(units) * seconds - SHARE) <= SHARE * FrameWork::FALL; };
    turn();
    CHECK(turn() == static_cast<uint64_t>(SHARE / 10e-6));

    // The clocks dropped: the frame it was measured in took twice what was counted. They rise again.
    job.costGpu(20e-6);
    turn();
    for (int f = 0; f < 4; ++f) turn();
    CHECK(isNear(turn(), 20e-6));
    job.costGpu(10e-6);
    for (int f = 0; f < 8; ++f) turn();
    CHECK(isNear(turn(), 10e-6));

    // Frames of ten units, so their spans are alike, the last of them at `seconds` a unit; then one of all its work, sized by what they told.
    const auto afterAlike = [&](double before, double seconds) {
        for (int f = 0; f < 101; ++f) {
            job.costGpu(f == 100 ? seconds : before);
            job.give(10);
            turn();
        }
        job.give(UINT64_MAX);
        return turn();
    };
    for (const double seconds : {3.6e-6, 4.4e-6}) {
        const double moved = 4e-6 + (seconds - 4e-6) * FrameWork::FALL;
        CHECK(std::abs(double(afterAlike(4e-6, seconds)) - SHARE / moved) <= 1.0);
    }
    // One span far from those before it, dearer or cheaper, moves it most of the way.
    for (const double seconds : {10e-6, 160e-6}) {
        const double learned = SHARE / double(afterAlike(40e-6, seconds));
        CHECK((learned - 40e-6) / (seconds - 40e-6) > 0.5);
    }

    // A span never answered teaches nothing, and the next still does.
    afterAlike(10e-6, 10e-6);
    job.costGpu(40e-6);
    turn();
    timer.lose();
    for (int f = 0; f < 5; ++f) turn();
    CHECK(isNear(turn(), 40e-6));
}

TEST("a GPU span that reads no time after others that read some does not open the GPU's budget, as a clock reads none for a time under its step") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    constexpr double UNIT = 10e-6;
    Work job("job", {1e-9, UNIT, UINT64_MAX, UINT64_MAX}, &timer);
    lane.add(job, 0, "job");
    const auto turn = [&] {
        const uint64_t units = frame(work, lane, job);
        timer.land();
        return units;
    };
    for (int f = 0; f < 20; ++f) turn();
    const uint64_t fit = static_cast<uint64_t>(SHARE / UNIT);
    REQUIRE(turn() == fit);

    // A frame of one unit, read as none.
    job.give(1);
    job.costGpu(0.0);
    turn();
    job.give(UINT64_MAX);
    job.costGpu(UNIT);
    CHECK(double(turn()) <= double(fit) * (1.0 + FrameWork::FALL));
}

TEST("a GPU span of a few units, its fixed cost most of it, neither holds a meter's estimate up nor raises one learned from many") {
    FrameWork work(&now);
    Timer timer;
    timer.fixed(50e-6);
    FrameWork::Lane lane(&timer);
    Work job("job", {0.0, 1e-9, UINT64_MAX, UINT64_MAX}, &timer);
    lane.add(job, 0, "job");

    // Its first span one unit, nearly all of it fixed: the spans after it soon take what a unit costs.
    uint64_t units = 0;
    for (int f = 0; f < 12; ++f) {
        units = frame(work, lane, job);
        timer.land();
    }
    CHECK(units > static_cast<uint64_t>(SHARE / 2e-9));

    // A span of one unit after them.
    job.give(1);
    frame(work, lane, job);
    timer.land();
    job.give(UINT64_MAX);
    CHECK(frame(work, lane, job) > units * 9 / 10);
}

TEST("a piece's cost apart from its units' is learned, and a piece takes the units what is left past it holds") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {1e-6, 0.0, UINT64_MAX, UINT64_MAX, 1, 300e-6});
    lane.add(job, 0, "job");

    // Pieces of different sizes tell the two costs apart.
    for (int f = 0; f < 4; ++f) frame(work, lane, job);
    const FrameWork::TimePoint began = g_now;
    CHECK(frame(work, lane, job) == static_cast<uint64_t>((SHARE - 300e-6) / 1e-6));
    CHECK(since(began) <= SHARE);

    // Its units cost twice as much: a few pieces show it.
    job.costCpu(2e-6);
    for (int f = 0; f < 6; ++f) frame(work, lane, job);
    const FrameWork::TimePoint after = g_now;
    const uint64_t units = frame(work, lane, job);
    CHECK(since(after) <= SHARE * (1.0 + FrameWork::FALL));
    CHECK(since(after) > SHARE * (1.0 - FrameWork::FALL));
    const double fit = (SHARE - 300e-6) / 2e-6;
    CHECK(units > static_cast<uint64_t>(fit * (1.0 - FrameWork::FALL)));
    CHECK(units < static_cast<uint64_t>(fit * (1.0 + FrameWork::FALL)));
}

TEST("a meter's first piece is a measure of its own: one far dearer than the rest, as a first use is, does not make the rest of its turn dear") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {1e-6, 0.0, UINT64_MAX, UINT64_MAX, 1, 0.0, 0.0, 0.45 * SHARE});
    lane.add(job, 0, "job");

    // Its first turn: the dear first piece, then pieces of two units, twice the first, while what is left holds that piece's cost.
    frame(work, lane, job);
    REQUIRE(job.largest() == 2u);
    // Its next piece is sized near what the rest cost, a unit a microsecond.
    frame(work, lane, job);
    CHECK(job.largest() > static_cast<uint64_t>(SHARE / 1e-6 / 2.0));
}

TEST("a piece whose cost apart from its units' passes the whole budget, the frame late whatever it does, takes as many units as the budget holds") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {1e-6, 0.0, UINT64_MAX, UINT64_MAX, 1, 3e-3});
    lane.add(job, 0, "job");

    // A smallest piece; its one measure cannot tell its two costs apart, so the next is twice it, which does. The pieces after it grow to what the budget holds.
    CHECK(frame(work, lane, job) == 1u);
    CHECK(frame(work, lane, job) == 2u);
    for (int f = 0; f < 5; ++f) CHECK(frame(work, lane, job) > 2u);
    CHECK(frame(work, lane, job) == static_cast<uint64_t>(SHARE / 1e-6));
}

TEST("a smallest piece dearer than the whole budget, of a fit that tells its two costs apart, runs as the frame's first") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {1e-6, 0.0, UINT64_MAX, 1000, 1, 200e-6});
    lane.add(job, 0, "job");

    // Pieces of one unit and of more: the fit tells a piece's 200 us from a unit's 1 us.
    for (int f = 0; f < 3; ++f) frame(work, lane, job);
    // A smallest piece past the share by its units: what is left past its cost a piece holds fewer.
    job.setLeast(1000);
    REQUIRE(200e-6 + 1000 * 1e-6 > SHARE);
    CHECK(frame(work, lane, job) == 1000u);
}

TEST("a piece whose cost apart from its units' passes the whole budget, its units' cost unseen past it, takes twice the units a frame at the least, until they see it") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {0.0, 0.0, UINT64_MAX, UINT64_MAX, 1, 3e-3});
    lane.add(job, 0, "job");

    // Pieces of 1 and 2 units cost the same: the fit is apart, its units costing nothing, so the units a budget holds cannot be told.
    CHECK(frame(work, lane, job) == 1u);
    uint64_t last = 1;
    for (int f = 0; f < 5; ++f) {
        const uint64_t units = frame(work, lane, job);
        CHECK(units >= 2 * last);
        last = units;
    }

    // Units that come to cost what the fit sees: the pieces then take what the budget holds of them.
    job.costCpu(10e-6);
    for (int f = 0; f < 4; ++f) frame(work, lane, job);
    CHECK(frame(work, lane, job) <= static_cast<uint64_t>(SHARE / 10e-6 * (1.0 + FrameWork::FALL)));
}

TEST("a piece whose fit sees nothing of what its units cost takes no more than would cost OVERRUN times the budget, were all of a piece's cost its units'") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    constexpr double   PIECE = 100e-6;
    constexpr uint64_t ALL   = 1000000;
    Work job("job", {0.0, 0.0, ALL, UINT64_MAX, 1, PIECE});
    lane.add(job, 0, "job");

    // Pieces of one cost whatever their units: once two sizes are measured, the fit's units cost nothing.
    frame(work, lane, job);
    frame(work, lane, job);
    for (int f = 0; f < 2; ++f) {
        const uint64_t before = job.largest();
        frame(work, lane, job);
        CHECK(job.largest() > before);
        CHECK(double(job.largest()) <= FrameWork::OVERRUN * SHARE / PIECE * double(before));
    }
    CHECK(job.done() < ALL);
}

TEST("a GPU piece that takes all it may of the GPU's share is the turn's last, though its fit sees nothing of what its units cost") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {0.0, 0.0, UINT64_MAX, UINT64_MAX, 1, 0.0, 100e-6}, &timer);
    lane.add(job, 0, "job");

    // A smallest piece, then one of the units its measure says, of the same cost: the fit's units cost nothing.
    frame(work, lane, job);
    timer.land();
    frame(work, lane, job);
    timer.land();
    const uint64_t before = job.pieces();
    frame(work, lane, job);
    CHECK(job.pieces() - before == 1u);
}

TEST("a GPU fit that sees nothing of what its units cost past a cost a piece charges a piece of no more units than the most it measured its cost a piece alone: as many such pieces run as that cost fits in the GPU's share") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {0.0, 0.0, UINT64_MAX, 3, 1, 0.0, 0.3 * SHARE}, &timer);
    lane.add(job, 0, "job");

    // A smallest piece, then one of three units at the same cost: the fit's units cost nothing, a piece of three its cost a piece.
    frame(work, lane, job);
    timer.land();
    frame(work, lane, job);
    timer.land();
    const uint64_t before = job.pieces();
    frame(work, lane, job);
    CHECK(job.pieces() - before == 3u);
}

TEST("a GPU span that reads no time, or a lane with no timer or one that times nothing, leaves the CPU's clock alone to bound the work") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work copies("copies", {10e-6, 0.0, UINT64_MAX, 1000}, &timer);
    lane.add(copies, 0, "copies");

    frame(work, lane, copies);
    timer.land();
    const uint64_t fit = static_cast<uint64_t>(SHARE / 10e-6);
    const auto bounded = [](uint64_t units) { return units >= fit - 1 && units <= fit; };
    CHECK(bounded(frame(work, lane, copies)));

    Timer unread;
    FrameWork::Lane untimed;
    Work blind("blind", {10e-6, 1.0, UINT64_MAX, 1000}, &unread);
    untimed.add(blind, 0, "blind");
    CHECK(bounded(frame(work, untimed, blind)));
    CHECK(unread.started() == 0u);

    Timer none(0);
    FrameWork::Lane timesNothing(&none);
    Work unseen("unseen", {10e-6, 1.0, UINT64_MAX, 1000}, &none);
    timesNothing.add(unseen, 0, "unseen");
    CHECK(bounded(frame(work, timesNothing, unseen)));
    CHECK(none.started() == 0u);
}

TEST("under the cover a piece takes units for as much as it costs besides, however near the budget that cost is or far past it: a frame lasts twice it at the most, and the work twice what its units cost") {
    constexpr double UNIT = 10e-6;
    const double units    = 50.0 * COVER / UNIT;
    for (const double share : {0.1, 0.6, 0.9, 0.99, 1.2, 6.0}) {
        const double piece = share * COVER;
        FrameWork work(&now);
        FrameWork::Lane lane;
        Work job("job", {UNIT, 0.0, static_cast<uint64_t>(units), UINT64_MAX, 1, piece});
        lane.add(job, 0, "job");

        const FrameWork::TimePoint began = g_now;
        double longest = 0.0;
        while (job.done() < static_cast<uint64_t>(units)) {
            const FrameWork::TimePoint from = g_now;
            REQUIRE(frame(work, lane, job, true) > 0u);
            longest = std::max(longest, since(from));
        }
        // A frame may end past the budget by a piece begun inside it.
        CHECK(longest <= std::max(COVER + piece, 2.0 * piece) * (1.0 + FrameWork::FALL));
        // Its first pieces, which double while nothing tells its two costs apart, come on top.
        CHECK(since(began) <= 2.0 * units * UNIT * (1.0 + FrameWork::FALL) + 16.0 * piece);
    }
}

TEST("under the cover only the frame's first piece takes units for as much as it costs besides: one after it that what is left does not hold waits") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work first("first", {0.5 * COVER, 0.0, 0});
    Work dear("dear", {1e-6, 0.0, UINT64_MAX, UINT64_MAX, 1, 0.6 * COVER});
    lane.add(first, 0, "first");
    lane.add(dear, 1, "dear");
    for (int f = 0; f < 6; ++f) frame(work, lane, dear, true);
    const auto worth = static_cast<uint64_t>(0.6 * COVER / 1e-6 * (1.0 - FrameWork::FALL));
    REQUIRE(frame(work, lane, dear, true) >= worth);

    first.give(1);
    CHECK(frame(work, lane, dear, true) == 0u);
    CHECK(frame(work, lane, dear, true) >= worth);
}

TEST("in play a piece that costs most of the budget besides its units takes the units the rest holds, though its first measure cannot tell the two costs apart") {
    constexpr double UNIT = 1e-6;
    for (const double share : {0.45, 0.6, 0.9}) {
        const double   piece = share * SHARE;
        const uint64_t holds = static_cast<uint64_t>((SHARE - piece) / UNIT);
        FrameWork work(&now);
        FrameWork::Lane lane;
        Work job("job", {UNIT, 0.0, UINT64_MAX, UINT64_MAX, 1, piece});
        lane.add(job, 0, "job");

        for (int f = 0; f < 10; ++f) frame(work, lane, job);
        // Then frames of as many, and a few that cut a piece in two, which tells its costs apart again.
        uint64_t done = 0;
        for (int f = 0; f < 100; ++f) {
            const FrameWork::TimePoint from = g_now;
            done += frame(work, lane, job);
            CHECK(since(from) <= 2.0 * SHARE);
        }
        CHECK(done >= 80 * holds);
    }
}

TEST("work whose pieces cost far past the covered frame's budget ends in few frames, whether that cost is even or varies from piece to piece, though first uses stall a driver") {
    // 70 ms a piece, times `factors`, and 0.24 ms a unit, as a driver without a GPU draws a world; the CPU's time a piece is past the budget too, so a frame runs one.
    const auto framesOf = [](const std::vector<uint64_t>& stalls, const std::vector<double>& factors) {
        FrameWork work(&now);
        Timer timer;
        FrameWork::Lane lane(&timer);
        Work job("job", {1e-9, 240e-6, 2400, UINT64_MAX, 1, 2.0 * COVER, 70e-3}, &timer);
        job.stallAt(stalls, 2.0);
        job.vary(factors);
        lane.add(job, 0, "job");
        uint32_t frames = 0;
        for (; job.done() < 2400 && frames < 1000; ++frames) {
            frame(work, lane, job, true);
            timer.land();
        }
        return frames;
    };
    // The 2400 units in pieces of twice 70 ms are nine, and the first pieces come on top.
    for (const std::vector<uint64_t>& stalls : {std::vector<uint64_t>{}, {0}, {0, 5}, {0, 5, 8}, {0, 1, 3, 7}, {0, 2, 5, 11, 40}}) {
        CHECK(framesOf(stalls, {1.0}) <= 30u);
        CHECK(framesOf(stalls, {1.0, 1.1, 0.95, 1.3, 0.9, 1.05, 0.98}) <= 30u);
    }
}

TEST("a meter whose every unit passes the budget takes two at the most, however long it runs") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work dear("dear", {1e-9, 3e-3, UINT64_MAX, UINT64_MAX}, &timer);
    lane.add(dear, 0, "dear");

    uint64_t most = 0;
    for (int f = 0; f < 2000; ++f) {
        most = std::max(most, frame(work, lane, dear));
        timer.land();
    }
    CHECK(most == 2u);
}

TEST("a piece dearer than the whole budget still runs, one a frame, as the frame's first of the CPU's work, and nothing after it") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work dear("dear", {3e-3});
    Work cheap("cheap", {10e-6});
    lane.add(dear, 0, "dear");
    lane.add(cheap, 1, "cheap");

    for (int f = 0; f < 3; ++f) {
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
        CHECK(dear.done() == uint64_t(f + 1));
    }
    CHECK(cheap.done() == 0u);

    // Once measured, one that other work went before in its frame waits, short of the frames a job waits at the most.
    FrameWork::Lane later;
    Work small("small", {10e-6, 0.0, 0});
    Work dearer("dearer", {3e-3, 0.0, 1});
    later.add(small, 0, "small");
    later.add(dearer, 1, "dearer");
    work.beginFrame(g_now, REFRESH, false);
    work.run(later);
    REQUIRE(dearer.done() == 1u);
    for (uint32_t f = 1; f < FrameWork::PROGRESS_FRAMES; ++f) {
        small.give(5);
        dearer.give(1);
        work.beginFrame(g_now, REFRESH, false);
        work.run(later);
    }
    CHECK(small.done() == 5u * (FrameWork::PROGRESS_FRAMES - 1));
    CHECK(dearer.done() == 1u);
}

TEST("jobs run by priority, and those of one priority take turns at going first") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    std::vector<std::string> log;
    Work a("a", {1e-6});
    Work b("b", {1e-6});
    Work c("c", {1e-6});
    lane.add(b, 1, "b");
    lane.add(a, 0, "a");
    lane.add(c, 1, "c");
    for (Work* job : {&a, &b, &c}) job->logTo(log);

    std::vector<std::string> orders;
    for (int f = 0; f < 3; ++f) {
        for (Work* job : {&a, &b, &c}) job->give(1);
        log.clear();
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
        std::string order;
        for (const std::string& name : log) order += name;
        orders.push_back(order);
    }
    CHECK(orders[0] == "abc");
    CHECK(orders[1] == "acb");
    CHECK(orders[2] == "abc");
}

TEST("a job that waits runs a smallest piece every few frames, however full the budget is") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work greedy("greedy", {3e-3});
    Work starved("starved", {100e-6, 0.0, UINT64_MAX, 50, 3});
    lane.add(greedy, 0, "greedy");
    lane.add(starved, 1, "starved");

    std::vector<int> ranIn;
    for (int f = 1; f <= 10; ++f) {
        const uint64_t before = starved.done();
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
        if (starved.done() != before) {
            ranIn.push_back(f);
            CHECK(starved.done() - before == 3u);
        }
    }
    const int every = int(FrameWork::PROGRESS_FRAMES) + 1;
    CHECK(ranIn == std::vector<int>{every, 2 * every});
}

TEST("a lane run many times in a frame is refused once in it, so it runs past the budget no sooner than one run once") {
    FrameWork work(&now);
    FrameWork::Lane before;
    FrameWork::Lane lane;
    Work greedy("greedy", {3e-3});
    Work asked("asked", {3e-3});
    before.add(greedy, 0, "greedy");
    lane.add(asked, 0, "asked");
    for (uint32_t f = 0; f < FrameWork::PROGRESS_FRAMES; ++f) {
        work.beginFrame(g_now, REFRESH, false);
        work.run(before);
        for (int run = 0; run < 10; ++run) work.run(lane);
    }
    CHECK(asked.done() == 0u);
    work.beginFrame(g_now, REFRESH, false);
    work.run(before);
    for (int run = 0; run < 10; ++run) work.run(lane);
    CHECK(asked.done() == 1u);
}

TEST("a meter refused every frame runs a smallest piece every few frames, though another meter of its job runs in each") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);

    // A piece of the CPU's each frame, then one the GPU has not measured.
    class TwoKinds final : public FrameJob {
        public:
            TwoKinds() = default;
            ~TwoKinds() override = default;

            TwoKinds(const TwoKinds& other) = delete;
            TwoKinds& operator=(const TwoKinds& other) = delete;

            TwoKinds(TwoKinds && other) = delete;
            TwoKinds& operator=(TwoKinds && other) = delete;

            std::optional<Piece> next() override { return copied ? Piece{1, 1, true} : Piece{0, 1, false}; }

            uint64_t run(uint64_t) override {
                pass(1e-6);
                sent  += copied ? 1 : 0;
                copied = true;
                return 1;
            }

            bool copied = false;
            int  sent   = 0;
    };
    Work known("known", {1e-6, 10e-6, UINT64_MAX, 10}, &timer);
    TwoKinds both;
    lane.add(known, 0, "known");
    frame(work, lane, known);
    timer.land();
    frame(work, lane, known);
    timer.land();

    FrameWork::Lane after(&timer);
    after.add(both, 0, "both");
    for (uint32_t f = 0; f <= FrameWork::PROGRESS_FRAMES; ++f) {
        CHECK(both.sent == 0);
        both.copied = false;
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
        timer.land();
        work.run(after);
    }
    CHECK(both.sent > 0);
}

TEST("a piece that did nothing is none of its run's: what a piece costs is learned of those that did something") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);

    // A piece costs the GPU 400 us and each of its units 1 us, and takes none past the frame's room, as an upload stops at a full stream.
    class Streamed final : public FrameJob {
        public:
            explicit Streamed(Timer& timer) : m_timer(timer) {}
            ~Streamed() override = default;

            Streamed(const Streamed& other) = delete;
            Streamed& operator=(const Streamed& other) = delete;

            Streamed(Streamed && other) = delete;
            Streamed& operator=(Streamed && other) = delete;

            std::optional<Piece> next() override { return Piece{0, 1, true}; }

            uint64_t run(uint64_t most) override {
                const uint64_t units = std::min(most, room);
                empty += units == 0 ? 1 : 0;
                room  -= units;
                done  += units;
                pass(1e-9);
                if (units > 0) m_timer.spend(400e-6 + 1e-6 * double(units));
                return units;
            }

            uint64_t room  = 0;
            uint64_t done  = 0;
            uint64_t empty = 0;

        private:
            Timer& m_timer;
    };
    Streamed job(timer);
    lane.add(job, 0, "streamed");
    const auto run = [&](uint64_t room) {
        const uint64_t before = job.done;
        job.room = room;
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
        timer.land();
        return job.done - before;
    };
    for (int f = 0; f < 60; ++f) run(100 * (1 + f % 3));
    REQUIRE(job.empty > 0u);
    const double fit = (SHARE - 400e-6) / 1e-6;
    CHECK(double(run(UINT64_MAX)) <= fit + 1.0);
}

TEST("a lane whose timer holds fewer spans than it started unread learns of the newest ones") {
    FrameWork work(&now);
    Timer timer(2);
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-9, 10e-6, UINT64_MAX, 1000}, &timer);
    lane.add(job, 0, "job");

    // Three spans, none read: the first is lost. The last says what a unit costs now, the one before it what it did.
    frame(work, lane, job);
    frame(work, lane, job);
    job.costGpu(300e-6);
    frame(work, lane, job);
    timer.land();
    CHECK(frame(work, lane, job) <= static_cast<uint64_t>(SHARE / 150e-6));
}

TEST("a job's pieces of each meter are timed apart, one span a meter a turn, and each meter learns its own cost") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);

    // Pieces of two meters in turn, the second dearer on the GPU.
    class Phases final : public FrameJob {
        public:
            explicit Phases(Timer& timer) : m_timer(timer) {}

            ~Phases() override = default;

            Phases(const Phases& other) = delete;
            Phases& operator=(const Phases& other) = delete;

            Phases(Phases && other) = delete;
            Phases& operator=(Phases && other) = delete;

            std::optional<Piece> next() override { return Piece{static_cast<uint8_t>(m_pieces % 2), 1, true}; }

            uint64_t run(uint64_t most) override {
                const uint64_t units = std::min<uint64_t>(most, 10);
                m_timer.spend((m_pieces % 2 == 0 ? 1e-6 : 50e-6) * double(units));
                pass(1e-6);
                ++m_pieces;
                return units;
            }

        private:
            Timer&   m_timer;
            uint64_t m_pieces = 0;
    };
    Phases job(timer);
    lane.add(job, 0, "phases");

    // Each meter unknown: one smallest piece, then the GPU takes nothing more.
    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    CHECK(timer.started() == 1u);
    timer.land();
    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    timer.land();

    // Both known: the turn's pieces take turns at the two meters, and each meter's first run is timed, each counted at its own cost.
    const uint64_t spans = timer.started();
    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    CHECK(timer.started() - spans == 2u);
    REQUIRE(work.report().size() == 1u);
    CHECK(std::string(work.report()[0].name) == "phases");
    CHECK(work.report()[0].worst.gpu <= SHARE + 1e-12);
    CHECK(work.report()[0].worst.gpu > SHARE - 50e-6);
    CHECK(work.report()[0].worst.units > 0u);
}

TEST("a job's report keeps the most it did in a turn and the most time a turn took, of the CPU and of the GPU, from when the worst was last forgotten") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {50e-6, 50e-6, 8}, &timer);
    lane.add(job, 0, "job");
    while (job.done() < 7) {
        REQUIRE(frame(work, lane, job) > 0u);
        timer.land();
    }
    REQUIRE(work.report().size() == 1u);
    const FrameWork::Spend most = work.report()[0].worst;
    REQUIRE(most.units > 1u);
    REQUIRE(most.cpu > 60e-6);
    REQUIRE(most.gpu > 60e-6);

    job.give(1);
    frame(work, lane, job);
    CHECK(work.report()[0].worst.units == most.units);
    CHECK(work.report()[0].worst.cpu == most.cpu);
    CHECK(work.report()[0].worst.gpu == most.gpu);
    work.forgetWorst();
    job.give(1);
    frame(work, lane, job);
    CHECK(work.report()[0].worst.units == 1u);
    CHECK(work.report()[0].worst.cpu < most.cpu);
}

TEST("a job that cannot go on ends its turn and counts as waiting") {
    FrameWork work(&now);
    FrameWork::Lane lane;

    // Has work it cannot do yet.
    class Blocked final : public FrameJob {
        public:
            Blocked() = default;
            ~Blocked() override = default;

            Blocked(const Blocked& other) = delete;
            Blocked& operator=(const Blocked& other) = delete;

            Blocked(Blocked && other) = delete;
            Blocked& operator=(Blocked && other) = delete;

            std::optional<Piece> next() override { return Piece{}; }

            uint64_t run(uint64_t) override {
                ++m_asked;
                return 0;
            }

            int asked() const { return m_asked; }

        private:
            int m_asked = 0;
    };
    Blocked blocked;
    Work after("after", {10e-6, 0.0, 5});
    lane.add(blocked, 0, "blocked");
    lane.add(after, 1, "after");

    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    CHECK(blocked.asked() == 1);
    CHECK(after.done() == 5u);

    // It waited in every frame, so it is asked though the budget is spent before its turn.
    for (uint32_t f = 1; f < FrameWork::PROGRESS_FRAMES; ++f) {
        work.beginFrame(g_now, REFRESH, false);
        work.run(lane);
    }
    const int asked = blocked.asked();
    Work greedy("greedy", {3e-3});
    FrameWork::Lane before;
    before.add(greedy, 0, "greedy");
    work.beginFrame(g_now, REFRESH, false);
    work.run(before);
    work.run(lane);
    CHECK(blocked.asked() == asked + 1);
}

TEST("in play first uses that stall a driver do not make a later frame give the GPU more than OVERRUN times its share, whatever they did to the fit") {
    struct Driver {
        double                piece;
        double                unit;
        double                stall;
        std::vector<uint64_t> at;
    };
    for (const Driver& driver : {Driver{0.5e-3, 50e-6, 5e-3, {1, 14}}, Driver{0.1e-3, 10e-6, 5e-3, {13, 187, 937}}, Driver{0.5e-3, 10e-6, 2e-3, {1, 13, 24}}}) {
        FrameWork work(&now);
        Timer timer;
        FrameWork::Lane lane(&timer);
        Work job("job", {1e-9, driver.unit, 40000, UINT64_MAX, 1, 0.0, driver.piece}, &timer);
        job.stallAt(driver.at, driver.stall);
        lane.add(job, 0, "job");

        for (int f = 0; f < 10000 && job.done() < 40000; ++f) {
            frame(work, lane, job);
            timer.land();
        }
        CHECK(job.done() == 40000u);
        CHECK(driver.piece + driver.unit * double(job.largest()) <= FrameWork::OVERRUN * SHARE);
    }
}

TEST("a piece is never given fewer units than its smallest, whatever its fit says, and one that cannot be halved is doubled") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {0.02 * SHARE, 0.0, UINT64_MAX, UINT64_MAX, 5, 0.5 * SHARE});
    lane.add(job, 0, "job");

    // Its one measure cannot tell its two costs apart, and half of it is no piece.
    CHECK(frame(work, lane, job) == 5u);
    CHECK(frame(work, lane, job) == 10u);

    // Dearer than the budget, its least past the units the budget holds.
    job.costPiece(2.0 * SHARE);
    for (int f = 0; f < 20; ++f) CHECK(frame(work, lane, job) >= 5u);
    job.setLeast(1000);
    for (int f = 0; f < 20; ++f) CHECK(frame(work, lane, job) >= 1000u);

    // Of one measure, its least then past twice it.
    FrameWork::Lane other;
    Work dear("dear", {2.0 * SHARE, 0.0, UINT64_MAX, UINT64_MAX});
    other.add(dear, 0, "dear");
    frame(work, other, dear);
    dear.setLeast(10);
    CHECK(frame(work, other, dear) == 10u);
}

TEST("a job whose units come to cost many times as much makes a frame late, and no frame after it takes more than OVERRUN times what the budget held before would cost now, nor in play a refresh") {
    constexpr double UNIT = 2e-6;
    for (const bool covered : {false, true}) {
        const double budget = covered ? COVER : SHARE;
        for (const double dearer : {2.0, 3.0, 5.3, 8.0}) {
            double longest = 0.0;  // Of the frames after the first late one.
            for (const double piece : {0.0, 0.1, 0.5}) {
                // A fit's measures differ from frame to frame, so the jump comes at each of thirty.
                for (int at = 100; at < 130; ++at) {
                    FrameWork work(&now);
                    FrameWork::Lane lane;
                    Work job("job", {UNIT, 0.0, UINT64_MAX, UINT64_MAX, 1, piece * budget});
                    lane.add(job, 0, "job");
                    for (int f = 0; f < at; ++f) frame(work, lane, job, covered);
                    job.costCpu(dearer * UNIT);
                    frame(work, lane, job, covered);
                    for (int f = 0; f < 20; ++f) {
                        const FrameWork::TimePoint from = g_now;
                        frame(work, lane, job, covered);
                        longest = std::max(longest, since(from));
                    }
                }
            }
            CHECK(longest < FrameWork::OVERRUN * dearer * budget);
            if (!covered) CHECK(longest < double(REFRESH));
        }
    }
}

TEST("a piece near the usual size, halved as its fit cannot tell its two costs apart, takes no more than the time left holds") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work job("job", {10e-6, 0.0, 0, UINT64_MAX});
    lane.add(job, 0, "job");

    // Frames of a piece of one size, then one of units that cost ten times as much, which is late.
    for (int f = 0; f < 60; ++f) {
        job.give(100);
        frame(work, lane, job);
    }
    job.costCpu(100e-6);
    job.give(100);
    frame(work, lane, job);

    job.give(UINT64_MAX);
    const FrameWork::TimePoint from = g_now;
    frame(work, lane, job);
    CHECK(since(from) <= SHARE);
}

TEST("under the cover work whose frames' own work passes the end of its time ends in as many frames as its cost takes in play") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    constexpr uint64_t UNITS = 2400;
    Work job("job", {10e-6, 0.0, UNITS, UINT64_MAX, 1, 50e-6});
    lane.add(job, 0, "job");

    int frames = 0;
    for (; job.done() < UNITS && frames < 1000; ++frames) {
        const FrameWork::TimePoint began = g_now;
        pass(1.01 * COVER);
        work.beginFrame(began, REFRESH, true);
        work.run(lane);
    }
    CHECK(frames <= 2 * static_cast<int>(double(UNITS) * 10e-6 / SHARE));
}

TEST("in play a job behind one that works every frame learns what a piece of it costs besides its units, though that is most of the budget or more than all of it") {
    constexpr double UNIT = 0.001 * SHARE;
    for (const double piece : {0.6, 1.5}) {
        FrameWork work(&now);
        FrameWork::Lane lane;
        Work little("little", {0.05 * SHARE, 0.0, 0});
        Work behind("behind", {UNIT, 0.0, UINT64_MAX, UINT64_MAX, 1, piece * SHARE});
        lane.add(little, 0, "little");
        lane.add(behind, 1, "behind");
        const auto turn = [&] {
            little.give(1);
            return frame(work, lane, behind);
        };
        for (int f = 0; f < 100; ++f) turn();

        // What the budget holds past `little` and its own cost a piece, or, where that passes the budget, as much as it holds past `little`, as often as a meter refused runs.
        constexpr int FRAMES = 20 * (int(FrameWork::PROGRESS_FRAMES) + 1);
        uint64_t done = 0;
        for (int f = 0; f < FRAMES; ++f) done += turn();
        const double holds = piece < 1.0 ? (0.95 - piece) * SHARE / UNIT * FRAMES : 0.95 * SHARE / UNIT * 20;
        CHECK(double(done) > 0.5 * holds);
        CHECK(little.done() == uint64_t(100 + FRAMES));
    }
}

TEST("GPU pieces far smaller than those before them are each charged a usual piece while the fit cannot tell a piece's cost from its units', and their own cost once it can") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-9, 0.0, 0, 1000, 1000, 0.0, 0.5 * SHARE}, &timer);
    lane.add(job, 0, "job");
    for (int f = 0; f < 40; ++f) {
        job.give(1000);
        frame(work, lane, job);
        timer.land();
    }

    // Pieces of a unit, as dear as those of a thousand: two fit.
    job.give(50);
    job.setLeast(1);
    job.setMost(1);
    const uint64_t before = job.pieces();
    frame(work, lane, job);
    CHECK(job.pieces() - before == 2u);

    // Pieces of two sizes, then those of a unit.
    Timer other;
    FrameWork::Lane apart(&other);
    Work sized("sized", {1e-9, 0.0005 * SHARE, 0, 1000, 1, 0.0, 0.01 * SHARE}, &other);
    apart.add(sized, 0, "sized");
    for (int f = 0; f < 40; ++f) {
        sized.setMost(f % 2 == 0 ? 1000 : 100);
        sized.give(f % 2 == 0 ? 1000 : 100);
        frame(work, apart, sized);
        other.land();
    }
    sized.setMost(1);
    sized.give(500);
    const double fits = 1.0 / 0.0105;
    CHECK(std::abs(double(frame(work, apart, sized)) - fits) <= fits * FrameWork::FALL);
}

TEST("under the cover the work takes three quarters of the refresh of the GPU") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    constexpr double UNIT = 100e-6;
    Work job("job", {1e-9, UNIT, UINT64_MAX, UINT64_MAX}, &timer);
    lane.add(job, 0, "job");

    uint64_t done = 0;
    for (int f = 0; f < 60; ++f) {
        done = frame(work, lane, job, true);
        timer.land();
    }
    CHECK(done == static_cast<uint64_t>(COVER / UNIT));
}

TEST("a GPU span of many pieces teaches what each of them costs besides its units") {
    FrameWork work(&now);
    Timer timer;
    FrameWork::Lane lane(&timer);
    Work job("job", {1e-9, 0.001 * SHARE, 0, 10, 1, 0.0, 0.05 * SHARE}, &timer);
    lane.add(job, 0, "job");

    // Ten units a frame, in one piece or in ten: only the pieces counted tell the two costs apart.
    for (int f = 0; f < 100; ++f) {
        job.setMost(f % 2 == 1 ? 1 : 10);
        job.give(10);
        frame(work, lane, job);
        timer.land();
    }
    job.setMost(1);
    job.give(60);
    const double pieces = 1.0 / 0.051;
    CHECK(std::abs(double(frame(work, lane, job)) - pieces) <= pieces * FrameWork::FALL);
}

TEST("a piece that did nothing counts the CPU's time it took: what runs after it has the rest") {
    FrameWork work(&now);
    FrameWork::Lane lane;
    Work empty("empty", {0.0, 0.0, UINT64_MAX, 0, 1, 0.5 * SHARE});
    Work after("after", {0.01 * SHARE});
    lane.add(empty, 0, "empty");
    lane.add(after, 1, "after");
    CHECK(frame(work, lane, after) <= 50u);
    CHECK(after.done() >= 49u);
}
