#include "core/frame_work.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

#include "vkm_log/assert.h"

#include "base/profiler.h"

namespace Vkm::Engine {

namespace {

constexpr uint64_t UNBOUNDED = std::numeric_limits<uint64_t>::max();

// No measure is surer than the clock's step.
constexpr double CLOCK_STEP = std::chrono::duration<double>(FrameWork::TimePoint::duration(1)).count();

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
    to.cpu        += cpu;
    to.gpuCharged += gpu;
    to.units      += units;
}

} // namespace

// A run of pieces that took seconds.
struct FrameLane::Measure {
    double seconds = 0.0;
    double pieces  = 0.0;
    double units   = 0.0;  ///< Of all the pieces together.
};

// A fit's sums over its measures, each measure by its weight: a measure is a run of k pieces of u units that took s seconds.
struct FrameLane::Sums {
    double pp = 0.0;  ///< Of k*k; zero until it has a measure.
    double pu = 0.0;  ///< Of k*u.
    double uu = 0.0;  ///< Of u*u.
    double ps = 0.0;  ///< Of k*s.
    double us = 0.0;  ///< Of u*s.
    double ss = 0.0;  ///< Of s*s.
    double ww = 0.0;  ///< Of the weights: how many measures it holds.

    // Count @p measure at @p weight.
    void add(const Measure& measure, double weight = 1.0);

    // Count the measures @p sums holds at @p weight times their own.
    void add(const Sums& sums, double weight = 1.0);

    // Count every measure it holds at @p weight times its own.
    void scale(double weight);

    // Whether its measures' sizes differ, so they tell a piece's cost besides its units from theirs.
    bool tellsApart() const { return pp * uu > pu * pu; }
};

// What a meter's pieces cost: the seconds of a piece besides its units, and the seconds of a unit, and how far a measure falls from them. Both are least-squares fits to the measures, neither below zero. Each measure counts in full until one falls further from the fit than noise would put one of its measures (surprising()), or more of them in a row fall on one side of it than noise would put among them (followDrift()), which makes those before it count less (learn()).
struct FrameLane::Fit : FrameLane::Sums {
    static constexpr double YOUNG = 3.0;  ///< The measures a fit needs to tell how far they fall from it: its two costs and one past them.

    Sums   before;          ///< After a surprise, its sums before it, until the next measure tells a stall from a change of cost. Empty otherwise.
    Sums   since;           ///< The measures since it kept its shape at a surprise's level, until they bear that shape out or take its place. Empty otherwise.
    Sums   sinceBefore;     ///< since as it was before the surprise, which a stall brings back with before.
    Sums   sameSide;        ///< The measures since the last that fell on the other side of the fit, a surprise or a stall: a run that noise would not keep on one side for long.
    int    side   = 0;      ///< The side of the fit sameSide fell on: 1 above, -1 below, 0 while it is empty.
    double fixed  = 0.0;    ///< The seconds of a piece besides its units.
    double unit   = 0.0;    ///< The seconds of a unit, mostPerUnit() at the most.
    double spread = 0.0;    ///< Seconds: how far a measure falls from the least-squares fit of its measures, as one standard error; a clock's step at the least, and zero while young().
    double newest = 0.0;    ///< The units a piece of its newest measure held.
    bool   apart  = false;  ///< Whether the unit's cost passes its own standard error, so the fit tells the two costs apart. Until then, and while a kept shape awaits measures to bear it out, the whole cost is taken for the units'.

    // The fit of @p sums.
    static Fit of(const Sums& sums);

    bool known() const { return pp > 0.0; }

    // Whether it holds fewer than YOUNG measures: a part of one past its two costs tells nothing of how far they fall.
    bool young() const { return ww < YOUNG; }

    // The seconds they took on average.
    double usualCost() const { return ps / pp; }

    // The seconds of a unit if a piece cost nothing besides its units: no unit costs more.
    double mostPerUnit() const { return us / uu; }

    // The seconds @p pieces of @p units in all take, as fitted.
    double cost(double pieces, double units) const { return fixed * pieces + unit * units; }

    // How far the size of @p pieces of @p units in all lies from those measured, in measures: the share of the fit a measure of it would move (a leverage).
    double leverage(double pieces, double units) const;

    // How far its measures fall from a fit of @p pieceCost and @p unitCost, as one standard error: a clock's step at the least, and zero while young().
    double spreadOf(double pieceCost, double unitCost) const;

    // The sum of the squares by which its measures fall from a fit of @p pieceCost and @p unitCost, each by its weight.
    double residual(double pieceCost, double unitCost) const;

    // The least-squares fit of its measures, whether or not it tells the two costs apart.
    Fit line() const;

    // What its measures alone allow, one standard error either way, though it may not tell the two costs apart.
    struct Bounds {
        double besidesLeast;  ///< The seconds of a piece besides its units, the least.
        double besidesMost;   ///< The same, the most.
        double unitMost;      ///< The seconds of a unit, the most.
    };

    Bounds bounds() const;

    // How far a measure of @p pieces of @p units in all may fall from cost(), as one standard error: the spread, and more the further its size is from those measured.
    double doubt(double pieces, double units) const;

    // The most units a piece may take of @p seconds for its units: their cost and its doubt together fit. UINT64_MAX where no number of units passes it.
    uint64_t unitsFor(double seconds) const;

    // The seconds a piece of @p units is charged: its cost, and no less than what the fit may be wrong by. That is usualCost() while the fit cannot tell the two costs apart, else its doubt over its cost.
    double charge(double units) const;

    // How many doubts from the fit a measure may fall before it surprises it: as far as noise would put one of its measures, where the count of its measures expected that far out is one. Of a fit that is not young().
    double surprising() const;

    // How many doubts a measure of @p seconds over @p pieces of @p units in all falls from the fit. A young fit, with no spread of its own, counts it from the costs its measures allow, by the whole of the lesser of it and the cost it passes.
    double off(double seconds, double pieces, double units) const;

    // Learn of a measure of @p seconds over @p pieces of @p units in all. One that falls further from the fit than surprising() makes those before it count less, until it falls that far from the fit learned with it, or where that leaves too few, keep their shape at its level (scaleToSurprise()); the one after a surprise may tell a stall (tellStall()).
    void learn(double seconds, uint64_t pieces, uint64_t units);

    // Whether @p measure, the one after a surprise, says the surprise was a stall: the fit before it expects it, or doubts it no more than the surprise's own fit. That fit then comes back without it.
    bool tellStall(const Measure& measure);

    // After @p measure, which fell on side @p fell of the fit, 0 for neither or a surprise or a stall: a run on one side longer than noise would put among the measures says the cost moved, so those before it count less, just so the run's shift of a piece's cost is within its standard error. Each run is weighed once, when it grows that long.
    void followDrift(const Measure& measure, int fell);

    // For a surprise that would leave too few measures, @p expected by the least-squares fit: keep the fit's shape as YOUNG measures at the surprise's level, their noise at that level too. Measures since an earlier kept shape that tell the two costs apart with @p measure take its place instead.
    void scaleToSurprise(const Measure& measure, double expected);

    // The fit's costs and spread, of its sums; where @p line, their least-squares fit, whether or not it tells the two costs apart.
    void refit(bool line = false);
};

struct FrameLane::Meter {
    Fit      cpu;
    Fit      gpu;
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

FrameLane::Fit FrameLane::Fit::of(const Sums& sums) {
    Fit fit;
    static_cast<Sums&>(fit) = sums;
    fit.refit();
    return fit;
}

void FrameLane::Sums::add(const Measure& measure, double weight) {
    const double k = measure.pieces;
    const double u = measure.units;
    const double s = measure.seconds;
    pp += weight * k * k;
    pu += weight * k * u;
    uu += weight * u * u;
    ps += weight * k * s;
    us += weight * u * s;
    ss += weight * s * s;
    ww += weight;
}

void FrameLane::Sums::add(const Sums& sums, double weight) {
    pp += weight * sums.pp;
    pu += weight * sums.pu;
    uu += weight * sums.uu;
    ps += weight * sums.ps;
    us += weight * sums.us;
    ss += weight * sums.ss;
    ww += weight * sums.ww;
}

void FrameLane::Sums::scale(double weight) {
    for (double* sum : {&pp, &pu, &uu, &ps, &us, &ss, &ww}) *sum *= weight;
}

void FrameLane::Fit::learn(double seconds, uint64_t pieces, uint64_t units) {
    // A run of no time still counts: a driver that pays for a copy at the call times none of it.
    if (units == 0 || pieces == 0 || !std::isfinite(seconds) || seconds < 0.0) return;
    const Measure measure{seconds, static_cast<double>(pieces), static_cast<double>(units)};
    double size = measure.units / measure.pieces;

    // A clock reads no time for any time under its step, so zero says nothing of how far off the fit is.
    bool decided = false;
    int  fell    = 0;
    if (known() && seconds > 0.0) {
        // The piece after a stall was sized by it: the size it stalled at stands as the newest.
        if (before.ww > 0.0) {
            const double stalledAt = newest;
            if (tellStall(measure)) size = std::max(size, stalledAt);
            decided = true;
        }
        const double off  = this->off(seconds, measure.pieces, measure.units);
        const double past = young() ? 1.0 : surprising();
        Sums with = since;
        with.add(measure);
        if (off > past) {
            // Those before it count so much less that it falls no further from the fit it makes than a measure may.
            const double beyond = off / past - 1.0;
            const double weight = young() ? 0.0 : leverage(measure.pieces, measure.units) / beyond;
            double older = std::min(1.0, weight);
            const double expected = young() ? 0.0 : line().cost(measure.pieces, measure.units);
            if (older * ww + 1.0 < YOUNG && expected > 0.0) {
                scaleToSurprise(measure, expected);
                newest = size;
                refit();
                followDrift(measure, 0);
                return;
            }
            if (older * ww + 1.0 < YOUNG) older = 0.0;
            scale(older);
            since.scale(older);
        } else {
            if (since.ww > 0.0 && with.tellsApart()) {
                // Measures of two sizes that it expects bear the kept shape out.
                since = {};
            }
            if (!decided && !young()) {
                const double from = seconds - line().cost(measure.pieces, measure.units);
                fell = (from > 0.0) - (from < 0.0);
            }
        }
    }
    add(measure);
    if (since.ww > 0.0) since.add(measure);
    newest = size;
    refit();
    if (decided) before = sinceBefore = {};
    if (seconds > 0.0) followDrift(measure, fell);
}

void FrameLane::Fit::followDrift(const Measure& measure, int fell) {
    if (fell != side) sameSide = {};
    side = fell;
    if (side == 0) return;
    sameSide.add(measure);
    // Noise puts a run of n measures on one side of the fit about ww / 2^n times among ww: once for the longest run it would make.
    if (ww * std::exp2(-sameSide.ww) >= 1.0 || sameSide.ww >= ww) return;
    const Sums run = sameSide;
    sameSide       = {};
    side           = 0;
    Sums rest = *this;
    rest.add(run, -1.0);
    // Whether the run's shift of a piece's cost from the least-squares fit, with those before it at @p weight, is within its standard error.
    const auto within = [&](double weight) {
        Fit fit;
        static_cast<Sums&>(fit) = rest;
        fit.scale(weight);
        fit.add(run);
        fit.refit(true);
        const double shift = run.ps - fit.fixed * run.pp - fit.unit * run.pu;
        return shift * shift <= fit.spread * fit.spread * run.pp;
    };
    if (within(1.0)) return;
    // The most weight that brings it within, leaving the fit YOUNG measures at the least. Halving finds it to the last bit: the shift grows with the weight.
    double low  = std::max(0.0, (YOUNG - run.ww) / rest.ww);
    double high = 1.0;
    for (double mid = 0.5 * (low + high); mid > low && mid < high; mid = 0.5 * (low + high)) {
        (within(mid) ? low : high) = mid;
    }
    static_cast<Sums&>(*this) = rest;
    scale(low);
    add(run);
    if (since.ww > 0.0) {
        since.add(run, -1.0);
        since.scale(low);
        since.add(run);
    }
    refit();
}

bool FrameLane::Fit::tellStall(const Measure& measure) {
    const Fit was = of(before);
    const double offBefore = was.off(measure.seconds, measure.pieces, measure.units);
    const double offNow    = off(measure.seconds, measure.pieces, measure.units);
    if (offBefore > std::max(was.surprising(), offNow)) return false;
    const Sums kept = sinceBefore;

    *this = was;
    since = kept;
    return true;
}

void FrameLane::Fit::scaleToSurprise(const Measure& measure, double expected) {
    Sums with = since;
    with.add(measure);
    if (since.ww > 0.0 && with.tellsApart()) {
        static_cast<Sums&>(*this) = with;
        since = before = sinceBefore = {};
        return;
    }
    before      = *this;
    sinceBefore = since;
    // The surprise sets the level, and is not counted again: on the fit at that level it falls on the line.
    const double level = measure.seconds / expected;
    const double noise = spread * level;
    scale(YOUNG / ww);
    ps *= level;
    us *= level;
    ss *= level * level;
    // Their noise at its level, as the one measure past the two costs, whatever the many measures held of it.
    const Fit kept = line();
    ss += noise * noise * (YOUNG - 2.0) - kept.residual(kept.fixed, kept.unit);
    since = {};
    since.add(measure);
}

double FrameLane::Fit::surprising() const {
    // Noise puts erfc(t / sqrt(2)) of the measures more than t doubts out; t where that is one of them. Halving finds it to the last bit: the share falls as t grows.
    const auto expected = [&](double t) { return ww * std::erfc(t / std::sqrt(2.0)); };
    double low  = 0.0;
    double high = 1.0;
    while (expected(high) > 1.0) high *= 2.0;
    for (double mid = 0.5 * (low + high); mid > low && mid < high; mid = 0.5 * (low + high)) {
        (expected(mid) > 1.0 ? low : high) = mid;
    }
    return high;
}

double FrameLane::Fit::off(double seconds, double pieces, double units) const {
    if (!young()) {
        // By the least-squares fit of its measures: one that takes the whole cost for its units' would pass a cost besides them for spread.
        const Fit fit = line();
        return std::abs(seconds - fit.cost(pieces, units)) / fit.doubt(pieces, units);
    }
    // A piece of more units costs no less than a usual one, nor more than its units at a usual one's cost a unit; one of fewer the other way round.
    const double each   = seconds / pieces;
    const double larger = units / pieces * pp / pu;
    const double least  = usualCost() * std::min(1.0, larger);
    const double most   = usualCost() * std::max(1.0, larger);
    // With no spread of its own, a young fit doubts by the whole of the lesser of the measure and the bound it passes.
    if (each < least) return (least - each) / each;
    return each > most ? (each - most) / most : 0.0;
}

void FrameLane::Fit::refit(bool line) {
    const double det   = pp * uu - pu * pu;
    const double most  = mostPerUnit();
    const double split = det > 0.0 ? std::clamp((us * pp - ps * pu) / det, 0.0, most) : most;
    const auto fit = [&](double perUnit) {
        unit  = perUnit;
        fixed = std::max(0.0, (ps - unit * pu) / pp);
    };
    fit(split);
    // The noise of its measures, about their least-squares fit, whichever costs it then takes.
    spread = spreadOf(fixed, unit);
    // A unit's cost within its own standard error of none is not told from the piece's, nor a shape kept at a surprise's level, which no measure has borne out.
    const bool told = since.ww <= 0.0 && split * split * det > spread * spread * pp;
    apart = !young() && det > 0.0 && (line || told);
    if (!apart && !line) fit(most);
}

double FrameLane::Fit::spreadOf(double pieceCost, double unitCost) const {
    if (young()) return 0.0;
    return std::max(CLOCK_STEP, std::sqrt(std::max(0.0, residual(pieceCost, unitCost)) / (ww - 2.0)));
}

double FrameLane::Fit::residual(double pieceCost, double unitCost) const {
    const double cross = pieceCost * ps + unitCost * us;
    return ss - 2.0 * cross + pieceCost * pieceCost * pp + 2.0 * pieceCost * unitCost * pu
        + unitCost * unitCost * uu;
}

FrameLane::Fit FrameLane::Fit::line() const {
    Fit fit = *this;
    fit.refit(true);
    return fit;
}

FrameLane::Fit::Bounds FrameLane::Fit::bounds() const {
    const double det = pp * uu - pu * pu;
    // Of one size alone, all of a piece's cost may be besides its units, or all of it theirs.
    if (det <= 0.0) return {0.0, usualCost(), mostPerUnit()};
    const Fit fit = line();
    const double besides  = fit.spread * std::sqrt(uu / det);
    const double unitMost = fit.unit + fit.spread * std::sqrt(pp / det);
    return {std::max(0.0, fit.fixed - besides), fit.fixed + besides, unitMost};
}

double FrameLane::Fit::leverage(double pieces, double units) const {
    if (!apart) return units * units / uu;
    return (pieces * pieces * uu - 2.0 * pieces * units * pu + units * units * pp) / (pp * uu - pu * pu);
}

double FrameLane::Fit::doubt(double pieces, double units) const {
    return spread * std::sqrt(1.0 + leverage(pieces, units));
}

uint64_t FrameLane::Fit::unitsFor(double seconds) const {
    if (seconds <= 0.0) return 0;
    const bool   split = apart;
    const double det   = pp * uu - pu * pu;
    const double slope = split ? unit : mostPerUnit();
    // The doubt of a piece of n units is spread * sqrt(a + 2bn + cn^2): n is the lesser root of (seconds - slope * n)^2 = that squared.
    const double var  = spread * spread;
    const double a    = split ? 1.0 + uu / det : 1.0;
    const double b    = split ? -pu / det : 0.0;
    const double c    = split ? pp / det : 1.0 / uu;
    const double quad = slope * slope - var * c;
    const double half = seconds * slope + var * b;
    const double rest = seconds * seconds - var * a;
    if (rest < 0.0) return 0;
    const double below = half + std::sqrt(std::max(0.0, half * half - quad * rest));
    if (below <= 0.0) return UNBOUNDED;
    const double units = rest / below;
    return units >= static_cast<double>(UNBOUNDED) ? UNBOUNDED : static_cast<uint64_t>(units);
}

double FrameLane::Fit::charge(double units) const {
    const double charged = cost(1.0, units) + doubt(1.0, units);
    return apart ? charged : std::max(charged, usualCost());
}

void FrameLane::push(const Record& record) {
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
        while (lane.m_held > 0 && lane.m_records[lane.m_oldest].span < timed->span) {
            lane.m_oldest = (lane.m_oldest + 1) % lane.m_records.size();
            --lane.m_held;
        }
        if (lane.m_held == 0 || lane.m_records[lane.m_oldest].span != timed->span) continue;
        const FrameLane::Record& record = lane.m_records[lane.m_oldest];
        FrameLane::Slot& slot = lane.m_slots[record.slot];
        slot.meters[record.meter].gpu.learn(timed->seconds, record.pieces, record.units);
        Report& report = reportOf(slot.name);
        report.gpuTimed = std::max(report.gpuTimed, timed->seconds);
        lane.m_oldest   = (lane.m_oldest + 1) % lane.m_records.size();
        --lane.m_held;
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

uint64_t FrameWork::fitting(double left, const FrameLane::Fit& fit, uint64_t least, bool must) const {
    if (left <= 0.0) return must ? least : 0;

    double forUnits = left - fit.fixed;
    if (must && m_covered)            forUnits = std::max(forUnits, fit.fixed);
    else if (must && forUnits <= 0.0) forUnits = left;
    uint64_t units = fit.unitsFor(forUnits);
    // One that runs whatever it costs, its doubt past the time, takes what its cost alone allows: the doubt would only cut what it does for that cost.
    if (must && units < least) units = unitsIn(forUnits, fit.unit);

    const auto     newest = static_cast<uint64_t>(fit.newest + 0.5);
    const uint64_t half   = (newest + 1) / 2;
    const uint64_t size   = std::max(units, least);
    if (!fit.apart && units < 2 * newest && (must || units >= least)) {
        // With a spread to bound it, twice the newest where its units' cost fits what is left past the piece's other cost; as the must rule above, all of left in play where that cost passes it, and as much as it under the cover.
        bool twice = false;
        if (!fit.young()) {
            const FrameLane::Fit::Bounds bounds = fit.bounds();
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
