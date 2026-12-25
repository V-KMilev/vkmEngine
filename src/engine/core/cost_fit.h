#pragma once

#include <cstdint>

namespace Vkm::Engine {

/// A run of pieces that took seconds.
struct CostMeasure {
    double seconds = 0.0;
    double pieces  = 0.0;
    double units   = 0.0;  ///< Of all the pieces together.
};

/**
 * @brief A fit's sums over its measures, each measure by its weight.
 *
 * In them a measure is a run of k pieces of u units that took s seconds.
 */
struct CostSums {
    double pp = 0.0;  ///< Of k*k; zero until it has a measure.
    double pu = 0.0;  ///< Of k*u.
    double uu = 0.0;  ///< Of u*u.
    double ps = 0.0;  ///< Of k*s.
    double us = 0.0;  ///< Of u*s.
    double ss = 0.0;  ///< Of s*s.
    double ww = 0.0;  ///< Of the weights: how many measures it holds.

    /// Count @p measure at @p weight.
    void add(const CostMeasure& measure, double weight = 1.0);

    /// Count the measures @p sums holds at @p weight times their own.
    void add(const CostSums& sums, double weight = 1.0);

    /// Count every measure it holds at @p weight times its own.
    void scale(double weight);

    /// Whether its measures' sizes differ, so they tell a piece's cost besides its units from theirs.
    bool tellsApart() const { return pp * uu > pu * pu; }
};

/**
 * @brief What the pieces of one meter cost, learned from what they took: the seconds of a piece besides its units, the seconds of a unit, and how far a measure falls from them.
 *
 * Both costs are least-squares fits to the measures, neither below zero. Each measure counts in full until one falls further from the fit than noise would put one of its measures (surprising()), or more of them in a row fall on one side of it than noise would put among them (followDrift()). Either makes those before it count less (docs/core/work-ahead-of-need.md, "What a piece costs is learned").
 */
class CostFit : private CostSums {
    public:
        /// What its measures alone allow, one standard error either way, though they may not tell the two costs apart.
        struct Bounds {
            double besidesLeast = 0.0;  ///< The seconds of a piece besides its units, the least.
            double besidesMost  = 0.0;  ///< The same, the most.
            double unitMost     = 0.0;  ///< The seconds of a unit, the most.
        };

    public:
        CostFit() = default;
        ~CostFit() = default;

        CostFit(const CostFit& other) = default;
        CostFit& operator=(const CostFit& other) = default;

        CostFit(CostFit && other) = default;
        CostFit& operator=(CostFit && other) = default;

    public:
        /**
         * @brief Learn of a run of pieces.
         *
         * One that falls further from the fit than surprising() makes those before it count less, until it falls that far from the fit learned with it. Where that would leave too few, they keep their shape at its level (scaleToSurprise()). The one after a surprise may tell a stall (tellStall()).
         *
         * @param seconds What the pieces took. 0 counts too; a time that is negative or not finite teaches nothing.
         * @param pieces  0 teaches nothing.
         * @param units   Of all the pieces together; 0 teaches nothing.
         */
        void learn(double seconds, uint64_t pieces, uint64_t units);

        /**
         * @brief The most units a piece may take of @p seconds for its units.
         *
         * @return As many as their cost and its doubt together fit in. UINT64_MAX where no number of units passes it.
         */
        uint64_t unitsFor(double seconds) const;

        /**
         * @brief The units a piece may take of @p seconds for its units by their cost alone, whatever its doubt.
         *
         * @return UINT64_MAX where a unit costs nothing.
         */
        uint64_t unitsAtCost(double seconds) const;

        /**
         * @brief The seconds a piece of @p units is charged: its cost, and no less than what the fit may be wrong by.
         *
         * That is usualCost() while the fit cannot tell the two costs apart, else its doubt over its cost.
         */
        double charge(double units) const;

        Bounds bounds() const;

        /// Whether it has a measure, which every question of what a piece costs needs.
        bool known() const { return pp > 0.0; }

        /// Whether it holds fewer than YOUNG measures: a part of one past its two costs tells nothing of how far they fall.
        bool young() const { return ww < YOUNG; }

        /**
         * @brief Whether a unit's cost passes its own standard error, so the fit tells the two costs apart.
         *
         * Until then, and while a kept shape awaits measures to bear it out, the whole cost is taken for the units'.
         */
        bool tellsCostsApart() const { return m_apart; }

        /// The seconds of a piece besides its units.
        double fixed() const { return m_fixed; }

        /// The units a piece of its newest measure held.
        double newest() const { return m_newest; }

    private:
        static constexpr double YOUNG = 3.0;  ///< The measures a fit needs to tell how far they fall from it: its two costs and one past them.

    private:
        /// The fit of @p sums.
        static CostFit of(const CostSums& sums);

        /// The seconds its pieces took on average.
        double usualCost() const { return ps / pp; }

        /// The seconds of a unit if a piece cost nothing besides its units: no unit costs more.
        double mostPerUnit() const { return us / uu; }

        /// The seconds @p pieces of @p units in all take, as fitted.
        double cost(double pieces, double units) const { return m_fixed * pieces + m_unit * units; }

        /// How far the size of @p pieces of @p units in all lies from those measured, in measures: the share of the fit a measure of it would move (a leverage).
        double leverage(double pieces, double units) const;

        /// How far its measures fall from a fit of @p pieceCost and @p unitCost, as one standard error: a clock's step at the least, and zero while young().
        double spreadOf(double pieceCost, double unitCost) const;

        /// The sum of the squares by which its measures fall from a fit of @p pieceCost and @p unitCost, each by its weight.
        double residual(double pieceCost, double unitCost) const;

        /// The least-squares fit of its measures, whether or not it tells the two costs apart.
        CostFit line() const;

        /// How far a measure of @p pieces of @p units in all may fall from cost(), as one standard error: the spread, and more the further its size is from those measured.
        double doubt(double pieces, double units) const;

        /**
         * @brief How many doubts from the fit a measure may fall before it surprises it.
         *
         * That is as far as noise would put one of its measures, where the count of its measures expected that far out is one.
         *
         * Call it on a fit that is not young().
         */
        double surprising() const;

        /**
         * @brief How many doubts a measure of @p seconds over @p pieces of @p units in all falls from the fit.
         *
         * A young fit, with no spread of its own, counts it from the costs its measures allow, by the whole of the lesser of it and the cost it passes.
         */
        double off(double seconds, double pieces, double units) const;

        /**
         * @brief Whether @p measure, the one after a surprise, says the surprise was a stall.
         *
         * It does where the fit before it expects it, or doubts it no more than the surprise's own fit. That fit then comes back without it.
         */
        bool tellStall(const CostMeasure& measure);

        /**
         * @brief Make the measures before a run on one side of the fit count less, once the run is longer than noise would put among them.
         *
         * Such a run says the cost moved. They count less just so the run's shift of a piece's cost is within its standard error. Each run is weighed once, when it grows that long.
         *
         * @param measure The newest one.
         * @param fell    The side of the fit it fell on, as m_side has it. 0 for neither, or a surprise or a stall.
         */
        void followDrift(const CostMeasure& measure, int fell);

        /**
         * @brief Keep the fit's shape as YOUNG measures at a surprise's level, their noise at that level too; for a surprise that would leave too few measures.
         *
         * Measures since an earlier kept shape that tell the two costs apart with @p measure take its place instead.
         *
         * @param measure  The surprise.
         * @param expected The seconds it takes by the least-squares fit.
         */
        void scaleToSurprise(const CostMeasure& measure, double expected);

        /**
         * @brief Work out the costs and the spread from the sums.
         *
         * @param line Take their least-squares fit, whether or not it tells the two costs apart.
         */
        void refit(bool line = false);

    private:
        CostSums m_before;          ///< After a surprise that kept the fit's shape, the sums before it, until the next measure tells a stall from a change of cost. Empty otherwise.
        CostSums m_since;           ///< The measures since it kept its shape at a surprise's level, until they bear that shape out or take its place. Empty otherwise.
        CostSums m_sinceBefore;     ///< m_since as it was before the surprise, which a stall brings back with m_before.
        CostSums m_sameSide;        ///< The measures since the last that fell on the other side of the fit, a surprise or a stall: a run that noise would not keep on one side for long.
        int      m_side   = 0;      ///< The side of the fit m_sameSide fell on: 1 above, -1 below, 0 while it is empty.
        double   m_fixed  = 0.0;    ///< The seconds of a piece besides its units.
        double   m_unit   = 0.0;    ///< The seconds of a unit, mostPerUnit() at the most.
        double   m_spread = 0.0;    ///< Seconds: how far a measure falls from the least-squares fit of its measures, as one standard error; a clock's step at the least, and zero while young().
        double   m_newest = 0.0;    ///< The units a piece of its newest measure held.
        bool     m_apart  = false;  ///< Whether it tells the two costs apart (tellsCostsApart()).
};

} // namespace Vkm::Engine
