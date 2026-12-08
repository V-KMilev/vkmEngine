#include "system/terrain/terrain_brush.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Vkm::Engine::TerrainBrush {

namespace {

// Moves at least one step while not there, so a light dab each frame still gets somewhere.
uint8_t toward(uint8_t value, float target, float t) {
    const float delta = (target - static_cast<float>(value)) * std::min(t, 1.0f);
    if (delta == 0.0f) return value;
    const float step = std::abs(delta) < 1.0f ? std::copysign(1.0f, delta) : delta;
    // Rounds half up, as lround does for a value never below zero, without the call.
    return static_cast<uint8_t>(std::clamp(static_cast<float>(value) + step, 0.0f, 255.0f) + 0.5f);
}

GridRegion regionUnder(const TerrainAsset& terrain, const Dab& dab) {
    GridRegion region;
    if (!terrain.hasValidGrid() || dab.radius <= 0.0f) return region;
    const int   last   = static_cast<int>(terrain.resolution) - 1;
    const float toGrid = 1.0f / terrain.spacing();
    const float half   = 0.5f * terrain.size;
    region.i0 = std::max(static_cast<int>(std::ceil((dab.center.x - dab.radius + half) * toGrid)), 0);
    region.j0 = std::max(static_cast<int>(std::ceil((dab.center.y - dab.radius + half) * toGrid)), 0);
    region.i1 = std::min(static_cast<int>(std::floor((dab.center.x + dab.radius + half) * toGrid)), last);
    region.j1 = std::min(static_cast<int>(std::floor((dab.center.y + dab.radius + half) * toGrid)), last);
    return region;
}

template<typename Fn>
GridRegion eachUnder(const TerrainAsset& terrain, const Dab& dab, Fn&& fn) {
    const GridRegion region = regionUnder(terrain, dab);
    // A vertex past the radius is skipped before its distance is taken.
    const float spacing = terrain.spacing();
    const float half    = 0.5f * terrain.size;
    const float reach   = dab.radius * dab.radius;
    for (int j = region.j0; j <= region.j1; ++j) {
        const float dz = static_cast<float>(j) * spacing - half - dab.center.y;
        for (int i = region.i0; i <= region.i1; ++i) {
            const float dx      = static_cast<float>(i) * spacing - half - dab.center.x;
            const float squared = dx * dx + dz * dz;
            if (squared >= reach) continue;
            const float share = dab.strength * falloff(dab, std::sqrt(squared));
            if (share > 0.0f) fn(static_cast<size_t>(j) * terrain.resolution + i, share);
        }
    }
    return region;
}

} // namespace

float falloff(const Dab& dab, float distance) {
    if (dab.radius <= 0.0f || distance >= dab.radius) return 0.0f;
    const float core = std::clamp(dab.hardness, 0.0f, 1.0f) * dab.radius;
    if (distance <= core) return 1.0f;
    const float t = (distance - core) / (dab.radius - core);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

bool hit(
    const TerrainAsset& terrain,
    const glm::vec3& origin,
    const glm::vec3& direction,
    float range,
    float& t
) {
    if (!terrain.hasValidGrid()) return false;
    // Only the span over the grid's square is marched.
    const float half = 0.5f * terrain.size;
    float enter = 0.0f;
    float leave = range;
    for (const int axis : {0, 2}) {
        if (direction[axis] == 0.0f) {
            if (std::abs(origin[axis]) > half) return false;
            continue;
        }
        float a = (-half - origin[axis]) / direction[axis];
        float b = (half - origin[axis]) / direction[axis];
        if (a > b) std::swap(a, b);
        enter = std::max(enter, a);
        leave = std::min(leave, b);
    }
    if (enter > leave) return false;

    const float step = 0.5f * terrain.spacing();
    // A march of more steps than the grid has heights is first cut to where the ray lies within the heights' span, a step to spare at each end.
    if ((leave - enter) / step > static_cast<float>(terrain.vertexCount())) {
        const auto [low, high] = std::minmax_element(terrain.heights.begin(), terrain.heights.end());
        if (direction.y == 0.0f) {
            if (origin.y > *high) return false;
        } else {
            float a = (*low - origin.y) / direction.y;
            float b = (*high - origin.y) / direction.y;
            if (a > b) std::swap(a, b);
            enter = std::max(enter, a - step);
            leave = std::min(leave, b + step);
            if (enter > leave) return false;
        }
    }

    const auto above = [&](float s) {
        const glm::vec3 p = origin + direction * s;
        return p.y - terrain.heightAt(p.x, p.z);
    };
    float was = enter;
    if (above(was) < 0.0f) return false;  // starts under the surface
    // Steps counted, not summed: far out, half a square is under a float's step of the distance, and a sum would stand still.
    for (uint64_t k = 1;; ++k) {
        const float at = std::min(enter + static_cast<float>(k) * step, leave);
        if (above(at) <= 0.0f) {
            float low  = was;
            float high = at;
            // A float's 24 bits: the crossing to the step's last bit.
            for (int halving = 0; halving < 24; ++halving) {
                const float mid = 0.5f * (low + high);
                (above(mid) > 0.0f ? low : high) = mid;
            }
            t = high;
            return true;
        }
        if (at >= leave) return false;
        was = at;
    }
}

GridRegion raise(TerrainAsset& terrain, const Dab& dab, float meters) {
    return eachUnder(terrain, dab, [&](size_t at, float share) { terrain.heights[at] += meters * share; });
}

GridRegion smooth(TerrainAsset& terrain, const Dab& dab) {
    // Means are taken from the heights before the dab, so the visiting order does not matter. The copy holds a ring of vertices round them, which their means read.
    const GridRegion under = regionUnder(terrain, dab);
    if (under.empty()) return under;
    const int side = static_cast<int>(terrain.resolution);
    const int a0   = std::max(under.i0 - 1, 0);
    const int a1   = std::min(under.i1 + 1, side - 1);
    const int b0   = std::max(under.j0 - 1, 0);
    const int b1   = std::min(under.j1 + 1, side - 1);
    const int wide = a1 - a0 + 1;
    std::vector<float> before(static_cast<size_t>(wide) * (b1 - b0 + 1));
    for (int b = b0; b <= b1; ++b) {
        const auto row = terrain.heights.begin() + static_cast<ptrdiff_t>(b) * side;
        std::copy(row + a0, row + a1 + 1, before.begin() + static_cast<ptrdiff_t>(b - b0) * wide);
    }
    const auto was = [&](int a, int b) { return before[static_cast<size_t>(b - b0) * wide + (a - a0)]; };
    return eachUnder(terrain, dab, [&](size_t at, float share) {
        const int i = static_cast<int>(at % terrain.resolution);
        const int j = static_cast<int>(at / terrain.resolution);
        float sum   = 0.0f;
        int   count = 0;
        for (int b = std::max(j - 1, 0); b <= std::min(j + 1, side - 1); ++b) {
            for (int a = std::max(i - 1, 0); a <= std::min(i + 1, side - 1); ++a) {
                sum += was(a, b);
                ++count;
            }
        }
        terrain.heights[at] += (sum / static_cast<float>(count) - was(i, j)) * std::min(share, 1.0f);
    });
}

GridRegion flatten(TerrainAsset& terrain, const Dab& dab, float height) {
    return eachUnder(terrain, dab, [&](size_t at, float share) {
        terrain.heights[at] += (height - terrain.heights[at]) * std::min(share, 1.0f);
    });
}

GridRegion paint(TerrainAsset& terrain, const Dab& dab, uint32_t layer) {
    if (layer >= TerrainAsset::WEIGHTS_PER_VERTEX) return {};
    return eachUnder(terrain, dab, [&](size_t at, float share) {
        // The others fade; the painted layer takes what they give up.
        uint8_t* shares = &terrain.weights[at * TerrainAsset::WEIGHTS_PER_VERTEX];
        int others = 0;
        for (uint32_t c = 0; c < TerrainAsset::WEIGHTS_PER_VERTEX; ++c) {
            if (c == layer) continue;
            shares[c] = toward(shares[c], 0.0f, share);
            others += shares[c];
        }
        shares[layer] = static_cast<uint8_t>(std::max(255 - others, 0));
    });
}

GridRegion grow(TerrainAsset& terrain, const Dab& dab, uint32_t foliage, float target) {
    if (foliage >= terrain.foliage.size() || !terrain.hasValidGrid()) return {};
    std::vector<uint8_t>& density = terrain.foliage[foliage].density;
    density.resize(terrain.heights.size(), 0);
    const float full = std::clamp(target, 0.0f, 1.0f) * 255.0f;
    return eachUnder(terrain, dab, [&](size_t at, float share) {
        density[at] = toward(density[at], full, share);
    });
}

} // namespace Vkm::Engine::TerrainBrush
