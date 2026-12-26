#include "core/frame_work.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <utility>

#include "vkm_log/assert.h"

#include "base/profiler.h"

namespace Vkm::Engine {

namespace {

double secondsBetween(FrameWork::TimePoint from, FrameWork::TimePoint to) {
    return std::chrono::duration<double>(to - from).count();
}

void add(FrameWork::Spend& to, double cpu, double gpu, uint64_t units) {
    to.cpu        += cpu;
    to.gpuCharged += gpu;
    to.units      += units;
}

// What a meter's pieces cost: a part whatever they hold, and a part for each unit (docs/core/work-ahead-of-need.md, "What a piece costs is learned").
class PieceCost {
    public:
        PieceCost() = default;
        ~PieceCost() = default;

        PieceCost(const PieceCost& other) = default;
        PieceCost& operator=(const PieceCost& other) = default;

        PieceCost(PieceCost && other) = default;
        PieceCost& operator=(PieceCost && other) = default;

        bool known() const { return m_newest.units > 0.0; }

        void learn(double seconds, uint64_t pieces, uint64_t units) {
            if (pieces == 0 || !std::isfinite(seconds) || seconds < 0.0) return;
            // A piece too short for its clock tells nothing beside one that was timed.
            if (seconds == 0.0 && m_newest.seconds > 0.0) return;

            const Measure piece = {static_cast<double>(units) / static_cast<double>(pieces), seconds / static_cast<double>(pieces)};
            // Over twice what was expected is a stall or a change, so what was learned before it goes. As it may be a stall, and so may the first, it sizes the next piece alone and is no part of a pair.
            if (!known() || piece.seconds > 2.0 * charge(piece.units)) {
                m_newest = piece;
                m_other  = Measure{};
                m_besides.reset();
                return;
            }

            if (m_other.units == 0.0) m_other = piece;
            else if (ratio(piece.units, m_newest.units) >= ratio(piece.units, m_other.units)) m_other = m_newest;
            if (ratio(piece.units, m_other.units) >= 2.0) {
                const double besides = (piece.seconds * m_other.units - m_other.seconds * piece.units) / (m_other.units - piece.units);
                m_besides = std::clamp(besides, 0.0, std::min(piece.seconds, m_other.seconds));
            }
            m_newest = piece;
        }

        double charge(double units) const {
            // A larger piece than the newest is charged as if all its cost were its units'.
            if (units > m_newest.units) return m_newest.seconds * units / m_newest.units;
            return besides() + perUnit() * units;
        }

        uint64_t fitting(double left, uint64_t least, bool must, bool covered) const {
            const bool twiceFits = m_newest.fitting(left) >= 2.0 * m_newest.units;

            double fits = 0.0;
            if (!m_besides && !twiceFits && m_newest.units >= 2.0 * static_cast<double>(least)) {
                // Another size tells the two parts apart, and half costs less than twice.
                fits = std::min(m_newest.units / 2.0, m_newest.fitting(left));
            } else {
                double room = left - besides();
                // A piece that runs whatever it costs takes enough units to be worth its cost besides them.
                if (must && covered)          room = std::max(room, besides());
                else if (must && room <= 0.0) room = left;
                const Measure& larger = m_other.units > m_newest.units ? m_other : m_newest;
                if (room > 0.0) fits = std::min(room / perUnit(), std::max(2.0 * larger.units, larger.fitting(left)));
            }
            if (fits < static_cast<double>(least)) return must ? least : 0;
            return fits < static_cast<double>(UINT64_MAX) ? static_cast<uint64_t>(fits) : UINT64_MAX;
        }

    private:
        struct Measure {
            double units   = 0.0;
            double seconds = 0.0;

            // The units that fit if all the cost is theirs, or twice as many where the piece was too short for its clock.
            double fitting(double left) const { return seconds > 0.0 ? units * left / seconds : 2.0 * units; }
        };

        static double ratio(double a, double b) { return std::max(a, b) / std::min(a, b); }

        // All of the newest piece's cost until two sizes are measured.
        double besides() const { return std::min(m_besides.value_or(m_newest.seconds), m_newest.seconds); }

        double perUnit() const { return (m_newest.seconds - besides()) / m_newest.units; }

    private:
        Measure               m_newest;   ///< No units before the first.
        Measure               m_other;    ///< An earlier piece, kept for its other size; no units after the first or a surprise.
        std::optional<double> m_besides;  ///< Seconds of a piece besides its units, from the two measures; none until one is at least twice the other.
};

} // namespace

struct FrameLane::Meter {
    PieceCost cpu;
    PieceCost gpu;
    uint32_t  waited  = 0;  ///< Frames with a piece of it refused since it last ran one.
    uint64_t  refused = 0;  ///< The last of them (FrameWork::m_frame).
    uint64_t  ran     = 0;  ///< The last frame it ran a piece in.
};

struct FrameLane::Slot {
    FrameJob                             job;
    uint8_t                              priority = 0;
    const char*                          name     = "";
    std::array<Meter, FrameWork::METERS> meters   = {};
};

// A GPU span awaiting its time.
struct FrameLane::Record {
    uint64_t span   = 0;
    uint32_t slot   = 0;
    uint8_t  meter  = 0;
    uint64_t pieces = 0;
    uint64_t units  = 0;
};

FrameLane::FrameLane(GpuTimer* timer)
    : m_timer(timer && timer->slots() > 0 ? timer : nullptr)
    , m_records(m_timer ? m_timer->slots() : 0) {}

FrameLane::~FrameLane() = default;

void FrameLane::add(FrameJob job, uint8_t priority, const char* name) {
    VKM_ASSERT(m_held == 0, "a job added to a lane while a span it timed awaits its time");
    VKM_ASSERT(m_slots.size() < FrameWork::JOBS, "a lane holds %zu jobs at the most", FrameWork::JOBS);
    // Behind its priority's jobs, so they keep the order added.
    const auto at = std::upper_bound(m_slots.begin(), m_slots.end(), priority, [](uint8_t p, const Slot& s) { return p < s.priority; });
    m_slots.insert(at, {std::move(job), priority, name, {}});
    // The turns index m_slots, which the insert moved.
    m_turns.assign(m_slots.size(), 0);
}

void FrameLane::push(const Record& record) {
    if (m_held == m_records.size()) dropOldest();
    m_records[(m_oldest + m_held) % m_records.size()] = record;
    ++m_held;
}

void FrameLane::dropOldest() {
    m_oldest = (m_oldest + 1) % m_records.size();
    --m_held;
}

FrameWork::FrameWork(Now now)
    : m_now(now) {
    beginFrame(m_now(), 0.0f, false);
}

void FrameWork::beginFrame(TimePoint began, float refreshSeconds, bool covered) {
    const double refresh = refreshSeconds > 0.0f ? refreshSeconds : DEFAULT_REFRESH;

    ++m_frame;
    m_covered  = covered;
    m_play     = PLAY_SHARE * refresh;
    m_share    = covered ? COVER_SHARE * refresh : m_play;
    m_until    = covered ? began + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(m_share)) : TimePoint::max();
    m_cpuSpent = 0.0;
    m_gpuSpent = 0.0;
}

double FrameWork::cpuLeft() const {
    const double play = std::max(0.0, m_play - m_cpuSpent);
    // Under the cover the frame's end binds, as the frame's own work counts too.
    return m_covered ? std::max(play, secondsBetween(m_now(), m_until)) : play;
}

double FrameWork::gpuLeft() const {
    return std::max(0.0, m_share - m_gpuSpent);
}

void FrameWork::forgetWorst() {
    for (Report& report : m_report) report = {report.name, {}, 0.0};
}

FrameWork::Report& FrameWork::reportOf(const char* name) {
    const auto found = std::find_if(m_report.begin(), m_report.end(), [&](const Report& report) { return std::strcmp(report.name, name) == 0; });
    if (found != m_report.end()) return *found;
    m_report.push_back({name, {}, 0.0});
    return m_report.back();
}

void FrameWork::run(FrameLane& lane) {
    collect(lane);

    // One priority at a time, lowest first; the job that went first last time goes last.
    const auto count = static_cast<uint32_t>(lane.m_slots.size());
    for (uint32_t begin = 0; begin < count;) {
        uint32_t end = begin + 1;
        while (end < count && lane.m_slots[end].priority == lane.m_slots[begin].priority) ++end;
        const uint32_t jobs  = end - begin;
        const uint32_t first = lane.m_turns[begin] % jobs;
        for (uint32_t k = 0; k < jobs; ++k) turn(lane, begin + (first + k) % jobs);
        lane.m_turns[begin] = (first + 1) % jobs;
        begin               = end;
    }
}

void FrameWork::collect(FrameLane& lane) {
    if (!lane.m_timer) return;
    while (const std::optional<GpuTimer::Timed> timed = lane.m_timer->read()) {
        // Spans are answered in the order they started: one older than the answer was lost, and one newer is still to come.
        while (lane.m_held > 0 && lane.m_records[lane.m_oldest].span < timed->span) lane.dropOldest();
        if (lane.m_held == 0 || lane.m_records[lane.m_oldest].span != timed->span) continue;
        const FrameLane::Record& record = lane.m_records[lane.m_oldest];
        FrameLane::Slot& slot = lane.m_slots[record.slot];
        slot.meters[record.meter].gpu.learn(timed->seconds, record.pieces, record.units);
        Report& report = reportOf(slot.name);
        report.gpuTimed = std::max(report.gpuTimed, timed->seconds);
        lane.dropOldest();
    }
}

void FrameWork::turn(FrameLane& lane, uint32_t index) {
    FrameLane::Slot& slot = lane.m_slots[index];
    PROFILE_SCOPE_NAMED(slot.name);

    Spend               spend;
    std::optional<Span> span;
    std::bitset<METERS> timed;
    bool wanted = false;

    while (std::optional<FrameJob::Piece> piece = slot.job.next()) {
        wanted = true;
        VKM_ASSERT(piece->meter < METERS && piece->least > 0, "a piece of a meter the job has, of a unit at least");
        piece->gpu = piece->gpu && lane.m_timer;
        FrameLane::Meter& meter = slot.meters[piece->meter];
        const uint64_t most = allowance(meter, *piece);
        uint64_t done = 0;
        if (most > 0) {
            if (span && span->meter != piece->meter) close(lane, span);
            if (!span) span = open(lane, index, *piece, timed);
            done = step(lane, slot, *piece, most, *span, spend);
        }
        if (done == 0) {
            if (meter.ran != m_frame && std::exchange(meter.refused, m_frame) != m_frame) ++meter.waited;
            break;
        }
        meter.ran    = m_frame;
        meter.waited = 0;
    }
    close(lane, span);

    if (!wanted) return;
    m_wanted = m_frame;
    Report& report = reportOf(slot.name);
    report.worst.cpu        = std::max(report.worst.cpu, spend.cpu);
    report.worst.gpuCharged = std::max(report.worst.gpuCharged, spend.gpuCharged);
    report.worst.units      = std::max(report.worst.units, spend.units);
    PROFILE_PLOT(slot.name, spend.cpu * 1e3);
}

FrameWork::Span FrameWork::open(FrameLane& lane, uint32_t slot, const FrameJob::Piece& piece, std::bitset<METERS>& timed) {
    Span span;
    span.meter = piece.meter;
    // One span a meter a turn; a later run of the meter is charged by what was learned alone.
    if (piece.gpu && !timed[piece.meter]) {
        timed.set(piece.meter);
        lane.push({lane.m_timer->start(), slot, piece.meter, 0, 0});
        span.gpu = true;
    }
    return span;
}

uint64_t FrameWork::step(FrameLane& lane, FrameLane::Slot& slot, const FrameJob::Piece& piece, uint64_t most, Span& span, Spend& spend) {
    FrameLane::Meter& meter = slot.meters[piece.meter];

    const TimePoint before = m_now();
    const uint64_t done = slot.job.run(most);
    const double cpu = secondsBetween(before, m_now());
    VKM_ASSERT(done <= most, "a job does no more than it was given");

    m_cpuSpent += cpu;
    if (done == 0) {
        add(spend, cpu, 0.0, 0);
        return 0;
    }

    double gpu = 0.0;
    if (piece.gpu) {
        // An unmeasured meter takes the rest of the GPU's share in play. Under the cover it takes none, so the measured meters still fill the share after its one piece.
        if (meter.gpu.known()) gpu = meter.gpu.charge(static_cast<double>(done));
        else if (!m_covered) gpu = gpuLeft();
    }

    // Only a meter's first piece of each frame is learned: those after it are sized by what it took, so they would come oftener where it was cheap.
    if (meter.ran != m_frame) meter.cpu.learn(cpu, 1, done);
    m_gpuSpent += gpu;
    if (span.gpu) {
        FrameLane::Record& record = lane.m_records[(lane.m_oldest + lane.m_held - 1) % lane.m_records.size()];
        record.pieces += 1;
        record.units  += done;
    }
    add(spend, cpu, gpu, done);
    return done;
}

void FrameWork::close(FrameLane& lane, std::optional<Span>& span) {
    if (!span) return;
    if (span->gpu) lane.m_timer->stop();
    span.reset();
}

uint64_t FrameWork::allowance(const FrameLane::Meter& meter, const FrameJob::Piece& piece) const {
    // A lane run again in the frame of its last refusal waits for the next frame.
    const bool due = meter.waited >= PROGRESS_FRAMES && meter.refused != m_frame;

    const double cpuLeft = this->cpuLeft();
    const bool cpuMust = due || m_cpuSpent == 0.0;
    uint64_t most = cpuMust || cpuLeft > 0.0 ? piece.least : 0;
    if (meter.cpu.known()) most = meter.cpu.fitting(cpuLeft, piece.least, cpuMust, m_covered);
    if (!piece.gpu || most == 0) return most;

    const bool gpuMust = due || m_gpuSpent == 0.0;
    // Until its GPU time is read, one smallest piece a frame: the cover is watched too, so a frame takes no more than one for each new meter.
    if (!meter.gpu.known()) return gpuMust && meter.ran != m_frame ? piece.least : 0;
    return std::min(most, meter.gpu.fitting(gpuLeft(), piece.least, gpuMust, m_covered));
}

} // namespace Vkm::Engine
