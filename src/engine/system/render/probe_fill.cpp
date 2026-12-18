#include "system/render/probe_fill.h"

#include <cstddef>
#include <map>

namespace Vkm::Engine {

namespace {

using Blend = std::map<uint32_t, float>;

// Cells X fastest, then Y, then Z: the layout the GPU volume holds.
struct Grid {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t z = 0;

    size_t index(uint32_t cx, uint32_t cy, uint32_t cz) const {
        return static_cast<size_t>(cx) + static_cast<size_t>(cy) * x + static_cast<size_t>(cz) * x * y;
    }
};

std::vector<size_t> sourcesBeside(
    const Grid& grid,
    const std::vector<bool>& sources,
    uint32_t cx,
    uint32_t cy,
    uint32_t cz
) {
    std::vector<size_t> from;
    const auto gather = [&](uint32_t nx, uint32_t ny, uint32_t nz) {
        const size_t n = grid.index(nx, ny, nz);
        if (sources[n]) from.push_back(n);
    };
    if (cx > 0)          gather(cx - 1, cy, cz);
    if (cx + 1 < grid.x) gather(cx + 1, cy, cz);
    if (cy > 0)          gather(cx, cy - 1, cz);
    if (cy + 1 < grid.y) gather(cx, cy + 1, cz);
    if (cz > 0)          gather(cx, cy, cz - 1);
    if (cz + 1 < grid.z) gather(cx, cy, cz + 1);
    return from;
}

// Only cells reached before the round are sources: a cell filled in it is not one until the next, so the visit order does not matter.
uint32_t spreadOneCell(const Grid& grid, std::vector<Blend>& blend, std::vector<bool>& reached) {
    const std::vector<bool> sources = reached;
    uint32_t filled = 0;
    for (uint32_t cz = 0; cz < grid.z; ++cz) {
        for (uint32_t cy = 0; cy < grid.y; ++cy) {
            for (uint32_t cx = 0; cx < grid.x; ++cx) {
                const size_t cell = grid.index(cx, cy, cz);
                if (sources[cell]) continue;
                const std::vector<size_t> from = sourcesBeside(grid, sources, cx, cy, cz);
                if (from.empty()) continue;

                const float share = 1.0f / static_cast<float>(from.size());
                for (const size_t n : from) {
                    for (const auto& [source, weight] : blend[n]) blend[cell][source] += weight * share;
                }
                reached[cell] = true;
                ++filled;
            }
        }
    }
    return filled;
}

} // namespace

std::vector<ProbeFill> probeFillWeights(
    const std::vector<bool>& trusted,
    uint32_t x,
    uint32_t y,
    uint32_t z
) {
    const size_t cells = static_cast<size_t>(x) * y * z;
    if (cells == 0 || trusted.size() != cells) return {};

    // Each cell as a blend of trusted ones: a trusted cell is itself, a refused one nothing yet.
    std::vector<Blend> blend(cells);
    uint32_t refused = 0;
    for (size_t i = 0; i < cells; ++i) {
        if (trusted[i]) {
            blend[i][static_cast<uint32_t>(i)] = 1.0f;
        } else {
            ++refused;
        }
    }
    // Nothing to repair, or nothing to repair it from.
    if (refused == 0 || refused == cells) return {};

    // One cell of spread a round, so the L1 diameter bounds the rounds. Bounded, so a wrong assumption ends unrepaired, not hung.
    const Grid grid{x, y, z};
    std::vector<bool> reached = trusted;
    uint32_t filled = 0;
    for (uint32_t round = 0; round < x + y + z && filled < refused; ++round) {
        filled += spreadOneCell(grid, blend, reached);
    }

    std::vector<ProbeFill> fills;
    fills.reserve(filled);
    for (size_t i = 0; i < cells; ++i) {
        if (trusted[i] || blend[i].empty()) continue;
        fills.push_back({static_cast<uint32_t>(i), {blend[i].begin(), blend[i].end()}});
    }
    return fills;
}

} // namespace Vkm::Engine
