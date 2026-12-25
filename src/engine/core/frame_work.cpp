#include "core/frame_work.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include "vkm_log/assert.h"

#include "base/profiler.h"
#include "core/cost_fit.h"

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

} // namespace

struct FrameLane::Meter {
    CostFit  cpu;
    CostFit  gpu;
    uint32_t waited  = 0;  ///< Frames with a piece of it refused since it last ran one.
    uint64_t refused = 0;  ///< The last of them (FrameWork::m_frame).
    uint64_t ran     = 0;  ///< The last frame it ran a piece in.
};

struct FrameLane::Slot {
    FrameJob*                            job      = nullptr;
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

void FrameLane::add(FrameJob& job, uint8_t priority, const char* name) {
    VKM_ASSERT(m_held == 0, "a job added to a lane while a span it timed awaits its time");
    VKM_ASSERT(m_slots.size() < FrameWork::JOBS, "a lane holds %zu jobs at the most", FrameWork::JOBS);
    Slot slot;
    slot.job      = &job;
    slot.priority = priority;
    slot.name     = name;
    // Behind its priority's jobs, so they keep the order added.
    const auto at = std::upper_bound(m_slots.begin(), m_slots.end(), priority, [](uint8_t p, const Slot& s) { return p < s.priority; });
    m_slots.insert(at, slot);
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

    while (std::optional<FrameJob::Piece> piece = slot.job->next()) {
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
    // One span a meter a turn; a later run of the meter is charged by its fit alone.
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
    const uint64_t done = slot.job->run(most);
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

    // A meter's first piece of each frame is a measure of its own, so its fit sizes the rest of the turn. Those after it are sized by what it took, so they would come oftener where it was cheap.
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
    if (meter.cpu.known()) most = fitting(cpuLeft, meter.cpu, piece.least, cpuMust);
    if (!piece.gpu || most == 0) return most;

    const bool gpuMust = due || m_gpuSpent == 0.0;
    // Until its GPU time is read, one smallest piece a frame: the cover is watched too, so a frame takes no more than one for each new meter.
    if (!meter.gpu.known()) return gpuMust && meter.ran != m_frame ? piece.least : 0;
    return std::min(most, fitting(gpuLeft(), meter.gpu, piece.least, gpuMust));
}

uint64_t FrameWork::fitting(double left, const CostFit& fit, uint64_t least, bool must) const {
    if (left <= 0.0) return must ? least : 0;

    double forUnits = left - fit.fixed();
    if (must && m_covered)            forUnits = std::max(forUnits, fit.fixed());
    else if (must && forUnits <= 0.0) forUnits = left;
    uint64_t units = fit.unitsFor(forUnits);
    // One that runs whatever it costs, its doubt past the time, takes what its cost alone allows: the doubt would only cut what it does for that cost.
    if (must && units < least) units = fit.unitsAtCost(forUnits);

    const auto     newest = static_cast<uint64_t>(fit.newest() + 0.5);
    const uint64_t half   = (newest + 1) / 2;
    const uint64_t size   = std::max(units, least);
    if (!fit.tellsCostsApart() && units < 2 * newest && (must || units >= least)) {
        // With a spread to bound it, twice the newest where its units' cost fits what is left past the piece's other cost; as the must rule above, all of left in play where that cost passes it, and as much as it under the cover.
        bool twice = false;
        if (!fit.young()) {
            const CostFit::Bounds bounds = fit.bounds();
            double room = left - bounds.besidesMost;
            if (must && m_covered)                       room = std::max(room, bounds.besidesLeast);
            else if (must && bounds.besidesLeast > left) room = left;
            twice = 2.0 * static_cast<double>(newest) * bounds.unitMost <= room;
        }
        // Else, what fits being more than half the newest, another size tells the costs apart: half in play, which saves the frame time, or twice what fits, which a covered frame may pass by.
        const bool halve = !m_covered && half < newest && half >= least;
        if (twice) units = 2 * newest;
        else if (2 * size > newest) units = halve ? half : 2 * std::min(newest, size);
    }
    if (units >= least) return units;
    return must ? least : 0;
}

} // namespace Vkm::Engine
