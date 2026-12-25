#pragma once

#include <cassert>
#include <cmath>
#include <cstdint>
#include <initializer_list>

#include <glm/gtc/constants.hpp>

namespace Vkm::Engine::PortableMath {

// Mathematical functions for the cook, which give the same result on every platform, unlike the C library's. They use only +, -, *, /, floor and sqrt on doubles.

namespace Detail {

constexpr double PIO2_HI   = 1.57079632673412561417e+00;  ///< The first 33 bits of pi / 2, so that k * PIO2_HI has no rounding error.
constexpr double PIO2_LO   = 6.07710050650619224932e-11;  ///< The rest of it: pi / 2 - PIO2_HI.
constexpr double TAN_PI_12 = 0.26794919243112270647;      ///< 2 - sqrt(3).

constexpr double MAX_QUARTERS = 1 << 20;  ///< The 20 bits of a double that PIO2_HI leaves to k.

/// sin(r) for |r| <= pi / 4, from its Taylor series up to r^19.
inline double sinNear(double r) {
    const double r2 = r * r;
    double sum = 1.0 / 121645100408832000.0;  // 1 / 19!
    for (const double inverse : {-1.0 / 355687428096000.0, 1.0 / 1307674368000.0, -1.0 / 6227020800.0,
                                 1.0 / 39916800.0, -1.0 / 362880.0, 1.0 / 5040.0, -1.0 / 120.0, 1.0 / 6.0}) {
        sum = sum * r2 + inverse;
    }
    // sin r = r - r^3 (1/3! - r^2/5! + ... - r^16/19!).
    return r - r * r2 * sum;
}

/// cos(r) for |r| <= pi / 4, from its Taylor series up to r^20.
inline double cosNear(double r) {
    const double r2 = r * r;
    double sum = 1.0 / 2432902008176640000.0;  // 1 / 20!
    for (const double inverse : {-1.0 / 6402373705728000.0, 1.0 / 20922789888000.0, -1.0 / 87178291200.0,
                                 1.0 / 479001600.0, -1.0 / 3628800.0, 1.0 / 40320.0, -1.0 / 720.0,
                                 1.0 / 24.0, -1.0 / 2.0}) {
        sum = sum * r2 + inverse;
    }
    return 1.0 + r2 * sum;
}

/// atan(u) for |u| <= 2 - sqrt(3), from its series up to u^29.
inline double atanNear(double u) {
    const double u2 = u * u;
    double sum = 0.0;
    for (int k = 14; k >= 0; --k) {
        const double term = 1.0 / static_cast<double>(2 * k + 1);
        sum = sum * u2 + ((k & 1) ? -term : term);
    }
    return u * sum;
}

/**
 * @brief atan(t) for 0 <= t <= 1.
 *
 * Above tan(pi / 12) it is pi / 6 plus the arctangent of the rest.
 */
inline double atanUnit(double t) {
    if (t <= TAN_PI_12) return atanNear(t);
    const double sqrt3 = glm::root_three<double>();
    return glm::pi<double>() / 6.0 + atanNear((t * sqrt3 - 1.0) / (sqrt3 + t));
}

/**
 * @brief An angle, split into the nearest quarter turn and the rest.
 */
struct Reduced {
    int    quarter = 0;    ///< From 0 to 3.
    double rest    = 0.0;  ///< From -pi / 4 to pi / 4.
};

inline Reduced reduce(double x) {
    const double k = std::floor(x * glm::two_over_pi<double>() + 0.5);
    assert(std::fabs(k) <= MAX_QUARTERS);
    return {static_cast<int>(static_cast<int64_t>(k) & 3), (x - k * PIO2_HI) - k * PIO2_LO};
}

} // namespace Detail

/// sin(@p x), for an @p x of at most 2^20 quarter turns either way.
inline double sin(double x) {
    const Detail::Reduced r = Detail::reduce(x);
    switch (r.quarter) {
        case 0:  return Detail::sinNear(r.rest);
        case 1:  return Detail::cosNear(r.rest);
        case 2:  return -Detail::sinNear(r.rest);
        default: return -Detail::cosNear(r.rest);
    }
}

/// cos(@p x), for an @p x of at most 2^20 quarter turns either way.
inline double cos(double x) {
    const Detail::Reduced r = Detail::reduce(x);
    switch (r.quarter) {
        case 0:  return Detail::cosNear(r.rest);
        case 1:  return -Detail::sinNear(r.rest);
        case 2:  return -Detail::cosNear(r.rest);
        default: return Detail::sinNear(r.rest);
    }
}

/**
 * @brief atan2(@p y, @p x), from -pi to pi.
 *
 * It is 0 when both are 0.
 */
inline double atan2(double y, double x) {
    const double ax = std::fabs(x);
    const double ay = std::fabs(y);
    if (ax == 0.0 && ay == 0.0) return 0.0;
    double angle = ay <= ax ? Detail::atanUnit(ay / ax) : glm::half_pi<double>() - Detail::atanUnit(ax / ay);
    if (x < 0.0) angle = glm::pi<double>() - angle;
    return y < 0.0 ? -angle : angle;
}

/**
 * @brief acos(@p x), from 0 to pi.
 *
 * @p x is clamped to [-1, 1].
 */
inline double acos(double x) {
    const double c = x < -1.0 ? -1.0 : (x > 1.0 ? 1.0 : x);
    return atan2(std::sqrt((1.0 - c) * (1.0 + c)), c);
}

/**
 * @brief The @p n th root of @p a.
 *
 * Newton's method from a start above the root. Each step makes the value smaller, and the first one that does not ends the search.
 *
 * @param a Above 0 and at most 1.
 * @param n At least 1.
 * @return a^(1/n).
 */
inline double root(double a, int n) {
    assert(a > 0.0 && a <= 1.0);
    double y = 1.0;
    while (true) {
        double below = 1.0;  // y^(n - 1)
        for (int k = 1; k < n; ++k) below *= y;
        const double next = y - (below * y - a) / (n * below);
        if (!(next < y)) return y;
        y = next;
    }
}

} // namespace Vkm::Engine::PortableMath
