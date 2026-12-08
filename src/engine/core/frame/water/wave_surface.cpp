#include "core/frame/water/wave_surface.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/gtc/constants.hpp>

#include "core/frame/water/swell.h"
#include "core/frame/water/wave_spectrum.h"

namespace Vkm::Engine {

WaveSurface WaveSurface::at(const WaveSettings& waves, double time) {
    return at(Swell::of(waves.shape), waves, time);
}

WaveSurface WaveSurface::at(std::shared_ptr<const Swell> swell, const WaveSettings& waves, double time) {
    WaveSurface surface;
    // Each surge rolls along its direction made unit; one with none to roll along is none.
    for (uint32_t i = 0; i < WaveSettings::MAX_SURGES; ++i) {
        const WaveSurge& surge = waves.surges[i];
        const float along = glm::length(surge.direction);
        if (!(along > 1e-6f)) continue;
        surface.surges[i]           = surge;
        surface.surges[i].direction = surge.direction / along;
    }
    surface.center      = waves.calmCenter;
    surface.calmRadius  = waves.calmRadius;
    surface.stillRadius = waves.stillRadius;
    surface.time        = time;
    if (swell) surface.swell = std::make_shared<const SwellMoment>(std::move(swell), cycleOf(time));
    return surface;
}

float WaveSurface::cycleOf(double time) {
    double into = std::fmod(time, WaveSpectrum::LOOP);
    if (into < 0.0) into += WaveSpectrum::LOOP;
    return float(into / WaveSpectrum::LOOP);
}

float WaveSurface::fadeAt(const glm::vec2& rest) const {
    if (stillRadius <= calmRadius) return 1.0f;
    const float r = glm::length(rest - center);
    const float u = glm::clamp((r - calmRadius) / (stillRadius - calmRadius), 0.0f, 1.0f);
    return 1.0f - u * u * (3.0f - 2.0f * u);
}

namespace {

// A surge's rise over the rest point, and its slopes by rest X and Z. Stated again in shaders/opengl/include/waves.glsl (surgeAt), term for term.
glm::vec3 surgeAt(const WaveSurge& surge, const glm::vec2& rest) {
    if (!(surge.height > 0.0f) || !(surge.halfWidth > 0.0f) || !(surge.halfLength > 0.0f)) {
        return glm::vec3(0.0f);
    }
    const glm::vec2 off  = rest - surge.center;
    const glm::vec2 side = {-surge.direction.y, surge.direction.x};
    const float u = glm::dot(off, surge.direction) / surge.halfWidth;
    const float v = glm::dot(off, side) / surge.halfLength;
    if (std::abs(u) >= 1.0f || std::abs(v) >= 1.0f) return glm::vec3(0.0f);
    const float bump   = 0.5f + 0.5f * std::cos(glm::pi<float>() * u);
    const float dBump  = -0.5f * glm::pi<float>() * std::sin(glm::pi<float>() * u) / surge.halfWidth;
    const float tapers = 1.0f - WaveSurface::SURGE_WHOLE;   // the share each end tapers over
    const float e      = glm::clamp((std::abs(v) - WaveSurface::SURGE_WHOLE) / tapers, 0.0f, 1.0f);
    const float taper  = 1.0f - e * e * (3.0f - 2.0f * e);
    const float dE     = (v < 0.0f ? -1.0f : 1.0f) / (tapers * surge.halfLength);
    const float dTaper = -6.0f * e * (1.0f - e) * dE;
    const glm::vec2 slope = surge.height * (dBump * taper * surge.direction + bump * dTaper * side);
    return {surge.height * bump * taper, slope.x, slope.y};
}

glm::vec3 surgesAt(const WaveSurface& surface, const glm::vec2& rest) {
    glm::vec3 sum(0.0f);
    for (const WaveSurge& surge : surface.surges) sum += surgeAt(surge, rest);
    return sum;
}

} // namespace

glm::vec3 WaveSurface::displacement(const glm::vec2& rest, float share) const {
    const float fade = fadeAt(rest);
    const glm::vec3 moved = swell && fade > 0.0f ? swell->offsetAt(rest) : glm::vec3(0.0f);
    // A surge only lifts the water: no carry across, so the inverse below steps over the swell alone.
    return (moved * fade + glm::vec3(0.0f, surgesAt(*this, rest).x, 0.0f)) * share;
}

namespace {

// The partial derivatives by rest X and Z: the surface's tangents.
struct Moved {
    glm::vec3 offset = glm::vec3(0.0f);
    glm::vec3 alongX = {1.0f, 0.0f, 0.0f};
    glm::vec3 alongZ = {0.0f, 0.0f, 1.0f};
};


glm::vec2 fadeSlope(const WaveSurface& surface, const glm::vec2& rest) {
    if (surface.stillRadius <= surface.calmRadius) return glm::vec2(0.0f);
    const glm::vec2 off = rest - surface.center;
    const float r    = glm::length(off);
    const float band = surface.stillRadius - surface.calmRadius;
    const float u    = (r - surface.calmRadius) / band;
    if (!(r > 0.0f) || u <= 0.0f || u >= 1.0f) return glm::vec2(0.0f);
    return -6.0f * u * (1.0f - u) / band * off / r;
}

// The fade's own slope tilts the tangents too, where it fades.
Moved movedAt(const WaveSurface& surface, const glm::vec2& rest, float share) {
    const float fade = surface.fadeAt(rest);
    glm::vec3   alongX(0.0f);
    glm::vec3   alongZ(0.0f);
    const glm::vec3 offset = surface.swell && fade > 0.0f
        ? surface.swell->movedAt(rest, alongX, alongZ)
        : glm::vec3(0.0f);
    const glm::vec2 slope = fadeSlope(surface, rest);
    const glm::vec3 surge = surgesAt(surface, rest);
    Moved moved;
    moved.offset = (offset * fade + glm::vec3(0.0f, surge.x, 0.0f)) * share;
    moved.alongX += (alongX * fade + offset * slope.x + glm::vec3(0.0f, surge.y, 0.0f)) * share;
    moved.alongZ += (alongZ * fade + offset * slope.y + glm::vec3(0.0f, surge.z, 0.0f)) * share;
    return moved;
}

// Newton's steps on the surface's tangents until it lands within INVERSE_TOLERANCE, a plain step back by the miss where the tangents fold; the nearest found where none does.
glm::vec2 restUnder(const WaveSurface& surface, const glm::vec2& point, float share) {
    glm::vec2 rest     = point;
    glm::vec2 nearest  = point;
    float     nearMiss = std::numeric_limits<float>::infinity();
    for (uint32_t i = 0; i < WaveSurface::INVERSE_STEPS; ++i) {
        const Moved moved = movedAt(surface, rest, share);
        const glm::vec2 miss = rest + glm::vec2(moved.offset.x, moved.offset.z) - point;
        const float off = glm::length(miss);
        if (off < nearMiss) {
            nearMiss = off;
            nearest  = rest;
        }
        if (off <= WaveSurface::INVERSE_TOLERANCE) break;
        // Where rest + offset goes as rest moves, on X and Z.
        const float xx   = moved.alongX.x, xz = moved.alongX.z, zx = moved.alongZ.x, zz = moved.alongZ.z;
        const float turn = xx * zz - zx * xz;
        rest -= turn > 0.0f ? glm::vec2(zz * miss.x - zx * miss.y, xx * miss.y - xz * miss.x) / turn : miss;
    }
    return nearest;
}

} // namespace

float WaveSurface::heightAt(const glm::vec2& point, float share) const {
    return displacement(restUnder(*this, point, share), share).y;
}

glm::vec3 WaveSurface::normalAt(const glm::vec2& point, float share) const {
    return sampleAt(point, share).normal;
}

WaveSample WaveSurface::sampleAt(const glm::vec2& point, float share) const {
    const Moved moved = movedAt(*this, restUnder(*this, point, share), share);
    return {moved.offset.y, glm::normalize(glm::cross(moved.alongZ, moved.alongX))};
}

float WaveSurface::significantHeight() const {
    return swell ? swell->swell().significantHeight() : 0.0f;
}

glm::vec2 WaveSurface::maxDisplacement() const {
    const glm::vec2 carried = swell ? swell->swell().maxDisplacement() : glm::vec2(0.0f);
    // Where surges cross, they add.
    float risen = 0.0f;
    for (const WaveSurge& surge : surges) risen += std::max(surge.height, 0.0f);
    return carried + glm::vec2(0.0f, risen);
}

WaveSurface WaveSurface::withoutSurges() const {
    WaveSurface calm = *this;
    calm.surges = {};
    return calm;
}

} // namespace Vkm::Engine
