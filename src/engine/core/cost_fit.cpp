#include "core/cost_fit.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace Vkm::Engine {

namespace {

constexpr uint64_t UNBOUNDED = std::numeric_limits<uint64_t>::max();

// No measure is surer than the clock's step.
constexpr double CLOCK_STEP = std::chrono::duration<double>(std::chrono::steady_clock::duration(1)).count();

uint64_t roundDown(double units) {
    return units >= static_cast<double>(UNBOUNDED) ? UNBOUNDED : static_cast<uint64_t>(units);
}

} // namespace

void CostSums::add(const CostMeasure& measure, double weight) {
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

void CostSums::add(const CostSums& sums, double weight) {
    pp += weight * sums.pp;
    pu += weight * sums.pu;
    uu += weight * sums.uu;
    ps += weight * sums.ps;
    us += weight * sums.us;
    ss += weight * sums.ss;
    ww += weight * sums.ww;
}

void CostSums::scale(double weight) {
    for (double* sum : {&pp, &pu, &uu, &ps, &us, &ss, &ww}) *sum *= weight;
}

void CostFit::learn(double seconds, uint64_t pieces, uint64_t units) {
    // A run of no time still counts: a driver that pays for a copy at the call times none of it.
    if (units == 0 || pieces == 0 || !std::isfinite(seconds) || seconds < 0.0) return;
    const CostMeasure measure{seconds, static_cast<double>(pieces), static_cast<double>(units)};
    double size = measure.units / measure.pieces;

    // A clock reads no time for any time under its step, so zero says nothing of how far off the fit is.
    bool decided = false;
    int  fell    = 0;
    if (known() && seconds > 0.0) {
        // The piece after a stall was sized by it: the size it stalled at stands as the newest.
        if (m_before.ww > 0.0) {
            const double stalledAt = m_newest;
            if (tellStall(measure)) size = std::max(size, stalledAt);
            decided = true;
        }
        const double off  = this->off(seconds, measure.pieces, measure.units);
        const double past = young() ? 1.0 : surprising();
        CostSums with     = m_since;
        with.add(measure);
        if (off > past) {
            // Those before it count so much less that it falls no further from the fit it makes than a measure may.
            const double beyond = off / past - 1.0;
            const double weight = young() ? 0.0 : leverage(measure.pieces, measure.units) / beyond;
            double older = std::min(1.0, weight);
            const double expected = young() ? 0.0 : line().cost(measure.pieces, measure.units);
            if (older * ww + 1.0 < YOUNG && expected > 0.0) {
                scaleToSurprise(measure, expected);
                m_newest = size;
                refit();
                followDrift(measure, 0);
                return;
            }
            if (older * ww + 1.0 < YOUNG) older = 0.0;
            scale(older);
            m_since.scale(older);
        } else {
            if (m_since.ww > 0.0 && with.tellsApart()) {
                // Measures of two sizes that it expects bear the kept shape out.
                m_since = {};
            }
            if (!decided && !young()) {
                const double from = seconds - line().cost(measure.pieces, measure.units);
                fell = (from > 0.0) - (from < 0.0);
            }
        }
    }
    add(measure);
    if (m_since.ww > 0.0) m_since.add(measure);
    m_newest = size;
    refit();
    if (decided) m_before = m_sinceBefore = {};
    if (seconds > 0.0) followDrift(measure, fell);
}

void CostFit::followDrift(const CostMeasure& measure, int fell) {
    if (fell != m_side) m_sameSide = {};
    m_side = fell;
    if (m_side == 0) return;
    m_sameSide.add(measure);
    // Noise puts a run of n measures on one side of the fit about ww / 2^n times among ww: once for the longest run it would make.
    if (ww * std::exp2(-m_sameSide.ww) >= 1.0 || m_sameSide.ww >= ww) return;
    const CostSums run = m_sameSide;
    m_sameSide = {};
    m_side     = 0;
    CostSums rest = *this;
    rest.add(run, -1.0);
    // Whether the run's shift of a piece's cost from the least-squares fit, with those before it at @p weight, is within its standard error.
    const auto within = [&](double weight) {
        CostFit fit;
        static_cast<CostSums&>(fit) = rest;
        fit.scale(weight);
        fit.add(run);
        fit.refit(true);
        const double shift = run.ps - fit.m_fixed * run.pp - fit.m_unit * run.pu;
        return shift * shift <= fit.m_spread * fit.m_spread * run.pp;
    };
    if (within(1.0)) return;
    // The most weight that brings it within, leaving the fit YOUNG measures at the least. Halving finds it to the last bit: the shift grows with the weight.
    double low  = std::max(0.0, (YOUNG - run.ww) / rest.ww);
    double high = 1.0;
    for (double mid = 0.5 * (low + high); mid > low && mid < high; mid = 0.5 * (low + high)) {
        (within(mid) ? low : high) = mid;
    }
    static_cast<CostSums&>(*this) = rest;
    scale(low);
    add(run);
    if (m_since.ww > 0.0) {
        m_since.add(run, -1.0);
        m_since.scale(low);
        m_since.add(run);
    }
    refit();
}

bool CostFit::tellStall(const CostMeasure& measure) {
    const CostFit was = of(m_before);
    const double offBefore = was.off(measure.seconds, measure.pieces, measure.units);
    const double offNow    = off(measure.seconds, measure.pieces, measure.units);
    if (offBefore > std::max(was.surprising(), offNow)) return false;
    const CostSums kept = m_sinceBefore;

    *this = was;
    m_since = kept;
    return true;
}

void CostFit::scaleToSurprise(const CostMeasure& measure, double expected) {
    CostSums with = m_since;
    with.add(measure);
    if (m_since.ww > 0.0 && with.tellsApart()) {
        static_cast<CostSums&>(*this) = with;
        m_since = m_before = m_sinceBefore = {};
        return;
    }
    m_before      = *this;
    m_sinceBefore = m_since;
    // The surprise sets the level, and is not counted again: on the fit at that level it falls on the line.
    const double level = measure.seconds / expected;
    const double noise = m_spread * level;
    scale(YOUNG / ww);
    ps *= level;
    us *= level;
    ss *= level * level;
    // Their noise at its level, as the one measure past the two costs, whatever the many measures held of it.
    const CostFit kept = line();
    ss += noise * noise * (YOUNG - 2.0) - kept.residual(kept.m_fixed, kept.m_unit);
    m_since = {};
    m_since.add(measure);
}

double CostFit::surprising() const {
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

double CostFit::off(double seconds, double pieces, double units) const {
    if (!young()) {
        // By the least-squares fit of its measures: one that takes the whole cost for its units' would pass a cost besides them for spread.
        const CostFit fit = line();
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

CostFit CostFit::of(const CostSums& sums) {
    CostFit fit;
    static_cast<CostSums&>(fit) = sums;
    fit.refit();
    return fit;
}

void CostFit::refit(bool line) {
    const double det   = pp * uu - pu * pu;
    const double most  = mostPerUnit();
    const double split = det > 0.0 ? std::clamp((us * pp - ps * pu) / det, 0.0, most) : most;
    const auto fit = [&](double perUnit) {
        m_unit  = perUnit;
        m_fixed = std::max(0.0, (ps - m_unit * pu) / pp);
    };
    fit(split);
    // The noise of its measures, about their least-squares fit, whichever costs it then takes.
    m_spread = spreadOf(m_fixed, m_unit);
    // A unit's cost within its own standard error of none is not told from the piece's, nor a shape kept at a surprise's level, which no measure has borne out.
    const bool told = m_since.ww <= 0.0 && split * split * det > m_spread * m_spread * pp;
    m_apart = !young() && det > 0.0 && (line || told);
    if (!m_apart && !line) fit(most);
}

double CostFit::spreadOf(double pieceCost, double unitCost) const {
    if (young()) return 0.0;
    return std::max(CLOCK_STEP, std::sqrt(std::max(0.0, residual(pieceCost, unitCost)) / (ww - 2.0)));
}

double CostFit::residual(double pieceCost, double unitCost) const {
    const double cross = pieceCost * ps + unitCost * us;
    return ss - 2.0 * cross + pieceCost * pieceCost * pp + 2.0 * pieceCost * unitCost * pu
        + unitCost * unitCost * uu;
}

CostFit CostFit::line() const {
    CostFit fit = *this;
    fit.refit(true);
    return fit;
}

CostFit::Bounds CostFit::bounds() const {
    const double det = pp * uu - pu * pu;
    // Of one size alone, all of a piece's cost may be besides its units, or all of it theirs.
    if (det <= 0.0) return {0.0, usualCost(), mostPerUnit()};
    const CostFit fit     = line();
    const double besides  = fit.m_spread * std::sqrt(uu / det);
    const double unitMost = fit.m_unit + fit.m_spread * std::sqrt(pp / det);
    return {std::max(0.0, fit.m_fixed - besides), fit.m_fixed + besides, unitMost};
}

double CostFit::leverage(double pieces, double units) const {
    if (!m_apart) return units * units / uu;
    return (pieces * pieces * uu - 2.0 * pieces * units * pu + units * units * pp) / (pp * uu - pu * pu);
}

double CostFit::doubt(double pieces, double units) const {
    return m_spread * std::sqrt(1.0 + leverage(pieces, units));
}

uint64_t CostFit::unitsFor(double seconds) const {
    if (seconds <= 0.0) return 0;
    const bool   split = m_apart;
    const double det   = pp * uu - pu * pu;
    const double slope = split ? m_unit : mostPerUnit();
    // The doubt of a piece of n units is spread * sqrt(a + 2bn + cn^2): n is the lesser root of (seconds - slope * n)^2 = that squared.
    const double var  = m_spread * m_spread;
    const double a    = split ? 1.0 + uu / det : 1.0;
    const double b    = split ? -pu / det : 0.0;
    const double c    = split ? pp / det : 1.0 / uu;
    const double quad = slope * slope - var * c;
    const double half = seconds * slope + var * b;
    const double rest = seconds * seconds - var * a;
    if (rest < 0.0) return 0;
    const double below = half + std::sqrt(std::max(0.0, half * half - quad * rest));
    if (below <= 0.0) return UNBOUNDED;
    return roundDown(rest / below);
}

uint64_t CostFit::unitsAtCost(double seconds) const {
    if (seconds <= 0.0) return 0;
    return m_unit > 0.0 ? roundDown(seconds / m_unit) : UNBOUNDED;
}

double CostFit::charge(double units) const {
    const double charged = cost(1.0, units) + doubt(1.0, units);
    return m_apart ? charged : std::max(charged, usualCost());
}

} // namespace Vkm::Engine
