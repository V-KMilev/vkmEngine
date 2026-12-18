#include "core/frame_work.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include "vkm_log/assert.h"

#include "base/profiler.h"

namespace Vkm::Engine {

namespace {

constexpr uint64_t UNBOUNDED = std::numeric_limits<uint64_t>::max();

double secondsBetween(FrameWork::TimePoint from, FrameWork::TimePoint to) {
    return std::chrono::duration<double>(to - from).count();
}

uint64_t unitsIn(double seconds, double unitSeconds) {
    if (seconds <= 0.0) return 0;
    if (unitSeconds <= 0.0) return UNBOUNDED;
    const double units = seconds / unitSeconds;
    return units >= static_cast<double>(UNBOUNDED) ? UNBOUNDED : static_cast<uint64_t>(units);
}

void add(FrameWork::Spend& to, double cpu, double gpu, uint64_t units) {
    to.cpu   += cpu;
    to.gpu   += gpu;
    to.units += units;
}

} // namespace

FrameWork::Lane::Lane(GpuTimer* timer)
    : m_timer(timer && timer->slots() > 0 ? timer : nullptr)
    , m_records(m_timer ? m_timer->slots() : 0) {}

void FrameWork::Lane::add(FrameJob& job, uint8_t priority, const char* name) {
    VKM_ASSERT(m_held == 0, "a job added to a lane while a span it timed awaits its time");
    VKM_ASSERT(m_slots.size() < JOBS, "a lane holds %zu jobs at the most", JOBS);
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

void FrameWork::Lane::Fit::learn(double seconds, uint64_t pieces, uint64_t units) {
    // A run of no time still counts: a driver that pays for a copy at the call times none of it.
    if (units == 0 || pieces == 0 || !std::isfinite(seconds) || seconds < 0.0) return;
    const auto   k    = static_cast<double>(pieces);
    const auto   u    = static_cast<double>(units);
    const double said = known() ? cost(k, u) : seconds;
    // A clock reads no time for any time under its step, so zero says nothing of how far off the fit is.
    const double off  = seconds > 0.0 ? std::max(seconds, said) / std::min(seconds, said) - 1.0 : 0.0;
    const double kept = std::pow(1.0 - FALL, std::max(1.0, off / FALL));

    pp = kept * pp + k * k;
    pu = kept * pu + k * u;
    uu = kept * uu + u * u;
    ps = kept * ps + k * seconds;
    us = kept * us + u * seconds;

    // Sizes that differed long ago no longer count, or their unit cost would hold every piece since to its least.
    const double det = pp * uu - pu * pu;
    apart = det > APART * pp * uu;
    unit  = apart ? std::clamp((us * pp - ps * pu) / det, 0.0, mostPerUnit()) : mostPerUnit();
    fixed = std::max(0.0, (ps - unit * pu) / pp);
}

double FrameWork::Lane::Fit::charge(double units) const {
    return std::max(cost(1.0, units), apart ? mostPerUnit() * units / OVERRUN : usualCost());
}

uint64_t FrameWork::Lane::Fit::usual() const {
    return static_cast<uint64_t>(pu / pp + 0.5);
}

void FrameWork::Lane::push(const Record& record) {
    if (m_held == m_records.size()) {
        m_oldest = (m_oldest + 1) % m_records.size();
        --m_held;
    }
    m_records[(m_oldest + m_held) % m_records.size()] = record;
    ++m_held;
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
    for (Report& report : m_report) report.worst = {};
}

FrameWork::Report& FrameWork::reportOf(const char* name) {
    const auto found = std::find_if(m_report.begin(), m_report.end(), [&](const Report& report) { return std::strcmp(report.name, name) == 0; });
    if (found != m_report.end()) return *found;
    m_report.push_back({name, {}});
    return m_report.back();
}

void FrameWork::run(Lane& lane) {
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
        begin = end;
    }
}

void FrameWork::collect(Lane& lane) {
    if (!lane.m_timer) return;
    while (const std::optional<GpuTimer::Timed> timed = lane.m_timer->read()) {
        // Spans are answered in the order they started: one older than the answer was lost, and one newer is still to come.
        while (lane.m_held > 0 && lane.m_records[lane.m_oldest].span < timed->span) {
            lane.m_oldest = (lane.m_oldest + 1) % lane.m_records.size();
            --lane.m_held;
        }
        if (lane.m_held == 0 || lane.m_records[lane.m_oldest].span != timed->span) continue;
        const Lane::Record& record = lane.m_records[lane.m_oldest];
        lane.m_slots[record.slot].meters[record.meter].gpu.learn(timed->seconds, record.pieces, record.units);
        lane.m_oldest = (lane.m_oldest + 1) % lane.m_records.size();
        --lane.m_held;
    }
}

void FrameWork::turn(Lane& lane, uint32_t index) {
    Lane::Slot& slot = lane.m_slots[index];
    PROFILE_SCOPE_NAMED(slot.name);

    Spend               spend;
    std::optional<Span> span;
    std::bitset<METERS> timed;
    std::bitset<METERS> ran;
    bool                wanted = false;

    while (std::optional<FrameJob::Piece> piece = slot.job->next()) {
        wanted = true;
        VKM_ASSERT(piece->meter < METERS && piece->least > 0, "a piece of a meter the job has, of a unit at least");
        piece->gpu = piece->gpu && lane.m_timer;
        Lane::Meter&   meter = slot.meters[piece->meter];
        const uint64_t most  = allowance(meter, *piece);
        uint64_t       done  = 0;
        if (most > 0) {
            if (span && span->meter != piece->meter) close(lane, slot, span);
            if (!span) span = open(lane, index, *piece, timed);
            done = step(lane, slot, *piece, most, *span, spend);
        }
        if (done == 0) {
            if (!ran[piece->meter] && std::exchange(meter.refused, m_frame) != m_frame) ++meter.waited;
            break;
        }
        ran.set(piece->meter);
        meter.waited = 0;
    }
    close(lane, slot, span);

    if (!wanted) return;
    m_wanted = m_frame;
    Report& report = reportOf(slot.name);
    report.worst.cpu   = std::max(report.worst.cpu, spend.cpu);
    report.worst.gpu   = std::max(report.worst.gpu, spend.gpu);
    report.worst.units = std::max(report.worst.units, spend.units);
    PROFILE_PLOT(slot.name, spend.cpu * 1e3);
}

FrameWork::Span FrameWork::open(Lane& lane, uint32_t slot, const FrameJob::Piece& piece, std::bitset<METERS>& timed) {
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

uint64_t FrameWork::step(Lane& lane, Lane::Slot& slot, const FrameJob::Piece& piece, uint64_t most, Span& span, Spend& spend) {
    Lane::Meter& meter = slot.meters[piece.meter];

    const TimePoint before = m_now();
    const uint64_t  done   = slot.job->run(most);
    const double    cpu    = secondsBetween(before, m_now());
    VKM_ASSERT(done <= most, "a job does no more than it was given");

    m_cpuSpent += cpu;
    if (done == 0) {
        add(spend, cpu, 0.0, 0);
        return 0;
    }

    double gpu = 0.0;
    if (piece.gpu) {
        // An unmeasured meter takes the rest of the GPU's share in play, and none under the cover, which hides a late GPU.
        if (meter.gpu.known()) gpu = meter.gpu.charge(static_cast<double>(done));
        else if (!m_covered) gpu = gpuLeft();
    }

    // A meter's first piece is a measure of its own, so its fit sizes the rest of the turn.
    if (!meter.cpu.known()) {
        meter.cpu.learn(cpu, 1, done);
    } else {
        span.pieces += 1;
        span.units  += done;
        span.cpu    += cpu;
    }
    m_gpuSpent += gpu;
    if (span.gpu) {
        Lane::Record& record = lane.m_records[(lane.m_oldest + lane.m_held - 1) % lane.m_records.size()];
        record.pieces += 1;
        record.units  += done;
    }
    add(spend, cpu, gpu, done);
    return done;
}

void FrameWork::close(Lane& lane, Lane::Slot& slot, std::optional<Span>& span) {
    if (!span) return;
    slot.meters[span->meter].cpu.learn(span->cpu, span->pieces, span->units);
    if (span->gpu) lane.m_timer->stop();
    span.reset();
}

uint64_t FrameWork::allowance(const Lane::Meter& meter, const FrameJob::Piece& piece) const {
    // A lane run again in the frame of its last refusal waits for the next frame.
    const bool due = meter.waited >= PROGRESS_FRAMES && meter.refused != m_frame;

    const double cpuLeft = this->cpuLeft();
    const bool   cpuMust = due || m_cpuSpent == 0.0;
    uint64_t     most    = cpuMust || cpuLeft > 0.0 ? piece.least : 0;
    if (meter.cpu.known()) most = fitting(cpuLeft, meter.cpu, piece.least, cpuMust);
    if (!piece.gpu || most == 0) return most;

    const bool gpuMust = due || m_gpuSpent == 0.0;
    if (!meter.gpu.known()) return gpuMust ? piece.least : 0;
    return std::min(most, fitting(gpuLeft(), meter.gpu, piece.least, gpuMust));
}

uint64_t FrameWork::fitting(double left, const Lane::Fit& fit, uint64_t least, bool must) const {
    if (left <= 0.0) return must ? least : 0;

    double forUnits = left - fit.fixed;
    if (must && m_covered)            forUnits = std::max(forUnits, fit.fixed);
    else if (must && forUnits <= 0.0) forUnits = left;
    uint64_t units = std::min(unitsIn(forUnits, fit.unit), unitsIn(OVERRUN * std::max(left, fit.usualCost()), fit.mostPerUnit()));

    const uint64_t usual = fit.usual();
    if (!fit.apart && units < 2 * usual && (must || units >= least)) {
        const uint64_t half = (usual + 1) / 2;
        units = half < usual && half >= least ? std::min(units, half) : 2 * usual;
    }
    if (units >= least) return units;
    return must ? least : 0;
}

} // namespace Vkm::Engine
