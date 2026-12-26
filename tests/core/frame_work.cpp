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
            if (m_slots > 0) m_spans.push_back({m_started, 0.0});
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

        void spend(double seconds) {
            if (m_open) m_spans.back().seconds += seconds;
        }

        void land() { m_done = m_spans.size() - (m_open ? 1 : 0); }

        uint64_t started() const { return m_started; }

    private:
        uint32_t          m_slots;  // One started past them, unread, loses the oldest.
        std::deque<Timed> m_spans;
        uint64_t          m_started = 0;
        size_t            m_done    = 0;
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
            pass(m_shape.cpuPiece + m_shape.cpu * double(units));
            const double varied = m_factors.empty() ? 1.0 : m_factors[m_pieces % m_factors.size()];
            if (m_timer) m_timer->spend(varied * m_shape.gpuPiece + m_shape.gpu * double(units));
            ++m_pieces;
            if (m_log) m_log->push_back(m_name);
            return units;
        }

        void give(uint64_t units) { m_shape.left = units; }

        void costGpu(double seconds) { m_shape.gpu = seconds; }

        void costCpu(double seconds) { m_shape.cpu = seconds; }

        void stallAt(std::vector<uint64_t> at, double seconds) {
            m_stalls = std::move(at);
            m_stall  = seconds;
        }

        void vary(std::vector<double> factors) { m_factors = std::move(factors); }

        void setLeast(uint64_t units) { m_shape.least = units; }

        void logTo(std::vector<std::string>& log) { m_log = &log; }

        uint64_t done() const { return m_done; }

    private:
        const char*               m_name;
        Shape                     m_shape;
        Timer*                    m_timer;
        std::vector<uint64_t>     m_stalls;
        std::vector<double>       m_factors;
        double                    m_stall  = 0.0;
        std::vector<std::string>* m_log    = nullptr;
        uint64_t                  m_done   = 0;
        uint64_t                  m_pieces = 0;
};

uint64_t frame(FrameWork& work, FrameLane& lane, Work& job, bool covered = false) {
    const uint64_t before = job.done();
    work.beginFrame(g_now, REFRESH, covered);
    work.run(lane);
    return job.done() - before;
}

} // namespace

TEST("in play the work takes a sixteenth of the refresh of the CPU, every lane of the frame together") {
    FrameWork work(&now);
    FrameLane first;
    FrameLane second;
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

TEST("under the cover the work takes three quarters of the refresh, on the CPU and the GPU, and never less than in play") {
    FrameWork work(&now);
    FrameLane lane;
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

    Timer timer;
    FrameLane drawn(&timer);
    Work draws("draws", {1e-9, 100e-6, UINT64_MAX, UINT64_MAX}, &timer);
    uint64_t done = 0;
    for (int f = 0; f < 60; ++f) {
        done = frame(work, drawn, draws, true);
        timer.land();
    }
    CHECK(done <= static_cast<uint64_t>(COVER / 100e-6));
    CHECK(done + 1 >= static_cast<uint64_t>(COVER / 100e-6));
}

TEST("a GPU job with no measure takes one smallest piece a frame, as the frame's first GPU work, then as many as its measured cost fits") {
    FrameWork work(&now);
    Timer timer;
    FrameLane lane(&timer);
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
    FrameLane after(&other);
    after.add(fresh, 0, "fresh");
    work.beginFrame(g_now, REFRESH, false);
    work.run(lane);
    work.run(after);
    CHECK(fresh.done() == 0u);
    work.beginFrame(g_now, REFRESH, false);
    work.run(after);
    CHECK(fresh.done() == 1u);
}

TEST("a GPU time that is zero or no number opens no budget, and without one the CPU's clock alone bounds the work") {
    const uint64_t fit = static_cast<uint64_t>(SHARE / 10e-6);
    FrameWork work(&now);
    Timer timer;
    FrameLane lane(&timer);
    Work job("job", {1e-6, 10e-6, UINT64_MAX, 1000}, &timer);
    lane.add(job, 0, "job");

    // Three measures tell a fit how far they fall from it.
    for (int f = 0; f < 3; ++f) {
        frame(work, lane, job);
        timer.land();
    }
    const uint64_t fit = static_cast<uint64_t>(SHARE / 10e-6);
    REQUIRE(frame(work, lane, job) == fit);
    for (const double nonsense : {std::nan(""), std::numeric_limits<double>::infinity(), -1.0}) {
        job.costGpu(nonsense);
        timer.land();
        frame(work, lane, job);
    const auto afterReading = [&](uint64_t units, double seconds) {
        job.give(units);
        job.costGpu(seconds);
        job.give(UINT64_MAX);
        job.costGpu(10e-6);
        timer.land();
        return frame(work, lane, job);
    };
    for (const double nonsense : {std::nan(""), std::numeric_limits<double>::infinity(), -1.0}) {
        CHECK(afterReading(UINT64_MAX, nonsense) == fit);
    }
    // A clock reads none for a time under its step, as one unit's.
    CHECK(afterReading(1, 0.0) <= fit);

TEST("a GPU span that reads no time after others that read some does not open the GPU's budget, as a clock reads none for a time under its step") {
    FrameWork work(&now);
    Timer timer;
    FrameLane lane(&timer);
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

    const auto bounded = [&](uint64_t units) { return units >= fit - 1 && units <= fit; };
    Timer silent;
    FrameLane costsNothing(&silent);
    Work copies("copies", {10e-6, 0.0, UINT64_MAX, 1000}, &silent);
    frame(work, costsNothing, copies);
    silent.land();
    CHECK(bounded(frame(work, costsNothing, copies)));

    Timer unread;
    FrameLane untimed;
    Work blind("blind", {10e-6, 1.0, UINT64_MAX, 1000}, &unread);
    untimed.add(blind, 0, "blind");
    CHECK(bounded(frame(work, untimed, blind)));
    CHECK(unread.started() == 0u);

    Timer none(0);
    FrameLane timesNothing(&none);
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
        FrameLane lane;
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
        CHECK(longest <= std::max(COVER + piece, 2.0 * piece));
        // Its first pieces, which double while nothing tells its two costs apart, come on top.
        CHECK(since(began) <= 2.0 * units * UNIT + 16.0 * piece);
    }
}

TEST("in play a piece that costs most of the budget besides its units takes the units the rest holds, though its first measure cannot tell the two costs apart") {
    constexpr double UNIT = 1e-6;
    for (const double share : {0.45, 0.6, 0.9}) {
        const double   piece = share * SHARE;
        const uint64_t holds = static_cast<uint64_t>((SHARE - piece) / UNIT);
        FrameWork work(&now);
        FrameLane lane;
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

TEST("loading ends in few frames, none much longer than the budget, however dear a piece is") {
    struct Loading {
        uint32_t frames  = 0;
        double   longest = 0.0;
        double   lasted  = 0.0;
    };
    const auto load = [](const Shape& shape, const std::vector<uint64_t>& stalls, const std::vector<double>& factors) {
        FrameWork work(&now);
        Timer timer(shape.gpuPiece > 0.0 ? 1024 : 0);
        FrameLane lane(&timer);
        Work job("job", shape, &timer);
        job.stallAt(stalls, 2.0);
        job.vary(factors);
        lane.add(job, 0, "job");

        Loading loading;
        const FrameWork::TimePoint began = g_now;
        for (; job.done() < shape.left; ++loading.frames) {
            const FrameWork::TimePoint from = g_now;
            REQUIRE(frame(work, lane, job, true) > 0u);
            timer.land();
            loading.longest = std::max(loading.longest, since(from));
        }
        loading.lasted = since(began);
        return loading;
    };

    constexpr double UNIT = 10e-6;
    const double units    = 50.0 * COVER / UNIT;
    for (const double share : {0.1, 0.6, 0.9, 0.99, 1.2, 6.0}) {
        const double piece   = share * COVER;
        const Loading loaded = load({UNIT, 0.0, static_cast<uint64_t>(units), UINT64_MAX, 1, piece}, {}, {});
        // A frame may end past the budget by a piece begun inside it.
        CHECK(loaded.longest <= std::max(COVER + piece, 2.0 * piece));
        CHECK(loaded.lasted <= 2.0 * units * UNIT + 16.0 * piece);
    }

    // 70 ms a piece, even or varied, and 0.24 ms a unit, as a driver without a GPU draws a world; the CPU's time a piece is past the budget too, so a frame runs one.
    const Shape drawn{1e-9, 240e-6, 2400, UINT64_MAX, 1, 2.0 * COVER, 70e-3};
    // The 2400 units in pieces of twice 70 ms are nine, and the first pieces come on top.
    for (const std::vector<uint64_t>& stalls : {std::vector<uint64_t>{}, {0}, {0, 5}, {0, 5, 8}, {0, 1, 3, 7}, {0, 2, 5, 11, 40}}) {
        CHECK(load(drawn, stalls, {}).frames <= 30u);
        CHECK(load(drawn, stalls, {1.0, 1.1, 0.95, 1.3, 0.9, 1.05, 0.98}).frames <= 30u);
    }
}

TEST("a piece dearer than the whole budget still runs, one a frame with nothing after it") {
    FrameWork work(&now);
    FrameLane lane;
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
    FrameLane later;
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

    // Its smallest may grow past what the budget holds and past the units measured.
    FrameLane last;
    Work growing("growing", {0.02 * SHARE, 0.0, UINT64_MAX, UINT64_MAX, 1, 2.0 * SHARE});
    frame(work, last, growing);
    for (const uint64_t least : {uint64_t(10), uint64_t(1000)}) {
        growing.setLeast(least);
        for (int f = 0; f < 20; ++f) CHECK(frame(work, last, growing) >= least);
    }
}

TEST("jobs run by priority, and those of one priority take turns at going first") {
    FrameWork work(&now);
    FrameLane lane;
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
    FrameLane lane;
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

TEST("a meter refused every frame runs a smallest piece every few frames, though another meter of its job runs in each") {
    FrameWork work(&now);
    Timer timer;
    FrameLane lane(&timer);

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

    FrameLane after(&timer);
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

TEST("a job's pieces of each meter are timed apart, one span a meter a turn, and each meter learns its own cost") {
    FrameWork work(&now);
    Timer timer;
    FrameLane lane(&timer);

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
    CHECK(work.report()[0].worst.gpuCharged <= SHARE + 1e-12);
    CHECK(work.report()[0].worst.gpuCharged > SHARE - 50e-6);
    CHECK(work.report()[0].worst.units > 0u);
}

TEST("a job that cannot go on ends its turn and counts as waiting") {
    FrameWork work(&now);
    FrameLane lane;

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
    FrameLane before;
    before.add(greedy, 0, "greedy");
    work.beginFrame(g_now, REFRESH, false);
    work.run(before);
    work.run(lane);
    CHECK(blocked.asked() == asked + 1);
}

TEST("a piece is never given fewer units than its smallest, whatever its fit says, and one that cannot be halved is doubled") {
    FrameWork work(&now);
    FrameLane lane;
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
    FrameLane other;
    Work dear("dear", {2.0 * SHARE, 0.0, UINT64_MAX, UINT64_MAX});
    other.add(dear, 0, "dear");
    frame(work, other, dear);
    dear.setLeast(10);
    CHECK(frame(work, other, dear) == 10u);
}

TEST("a job whose units come to cost many times as much makes one frame late where its pieces cost only their units, and at most the three measures a fit needs to tell its two costs apart where they cost a piece too: no frame after it lasts more than twice the budget, nor in play a refresh") {
    constexpr double UNIT = 2e-6;
    for (const bool covered : {false, true}) {
        const double budget = covered ? COVER : SHARE;
        for (const double dearer : {2.0, 3.0, 5.3, 8.0}) {
            double longest = 0.0;  // Of the frames after the first late one.
            for (const double piece : {0.0, 0.1, 0.5}) {
                // A fit's measures differ from frame to frame, so the jump comes at each of thirty.
                for (int at = 100; at < 130; ++at) {
                    FrameWork work(&now);
                    FrameLane lane;
                    Work job("job", {UNIT, 0.0, UINT64_MAX, UINT64_MAX, 1, piece * budget});
                    lane.add(job, 0, "job");
                    for (int f = 0; f < at; ++f) frame(work, lane, job, covered);
                    job.costCpu(dearer * UNIT);
                    FrameWork::TimePoint from = g_now;
                    frame(work, lane, job, covered);
                    uint32_t late = since(from) > budget ? 1u : 0u;
                    for (int f = 0; f < 20; ++f) {
                        from = g_now;
                        frame(work, lane, job, covered);
                        late   += since(from) > budget ? 1u : 0u;
                        longest = std::max(longest, since(from));
                    }
                    // Under the cover a piece may last twice what its measures say fits.
                    if (covered) continue;
                    CHECK(late >= 1u);
                    CHECK(late <= (piece > 0.0 ? 3u : 1u));
                }
            }
            // Twice what its measures say fits, at the most.
            CHECK(longest <= 2.0 * budget);
            if (!covered) CHECK(longest < double(REFRESH));
        }
    }
}

TEST("in play a job behind one that works every frame learns what a piece of it costs besides its units, though that is most of the budget or more than all of it") {
    constexpr double UNIT = 0.001 * SHARE;
    for (const double piece : {0.6, 1.5}) {
        FrameWork work(&now);
        FrameLane lane;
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
