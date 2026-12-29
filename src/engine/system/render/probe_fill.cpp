#include "system/render/probe_fill.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <utility>

#include <glm/glm.hpp>

#include "system/render/probe_walls.h"

namespace Vkm::Engine {

namespace {

using Blend = std::map<uint32_t, float>;

// Cells X fastest, then Y, then Z: the layout the GPU volume holds.
size_t indexOf(const glm::uvec3& grid, uint32_t cx, uint32_t cy, uint32_t cz) {
    return static_cast<size_t>(cx) + static_cast<size_t>(cy) * grid.x + static_cast<size_t>(cz) * grid.x * grid.y;
}

// The sources beside a cell, and how open the way to each is; with no walls given, wholly. A cell on the face of a wall takes only those that see the face.
std::vector<std::pair<size_t, float>> sourcesBeside(
    const glm::uvec3& grid,
    const std::vector<bool>& sources,
    const std::vector<ProbeWalls>& walls,
    uint32_t cx,
    uint32_t cy,
    uint32_t cz
) {
    const size_t cell = indexOf(grid, cx, cy, cz);
    std::vector<std::pair<size_t, float>> open;
    std::vector<std::pair<size_t, float>> facing;
    const auto gather = [&](int axis, uint32_t nx, uint32_t ny, uint32_t nz) {
        const size_t n = indexOf(grid, nx, ny, nz);
        if (!sources[n]) return;
        // The first of the two holds the way between them.
        const ProbeWalls between = walls.empty() ? ProbeWalls{} : walls[std::min(cell, n)];
        const uint8_t closes     = between.closes[axis];
        if (closes < 255) open.emplace_back(n, static_cast<float>(255 - closes));
        else if (between.place[axis] == (cell < n ? 0 : 255)) facing.emplace_back(n, 1.0f);
    };
    if (cx > 0)          gather(0, cx - 1, cy, cz);
    if (cx + 1 < grid.x) gather(0, cx + 1, cy, cz);
    if (cy > 0)          gather(1, cx, cy - 1, cz);
    if (cy + 1 < grid.y) gather(1, cx, cy + 1, cz);
    if (cz > 0)          gather(2, cx, cy, cz - 1);
    if (cz + 1 < grid.z) gather(2, cx, cy, cz + 1);
    return facing.empty() ? open : facing;
}

// Only cells reached before the round are sources: a cell filled in it is not one until the next, so the visit order does not matter.
uint32_t spreadOneCell(
    const glm::uvec3& grid,
    const std::vector<ProbeWalls>& walls,
    std::vector<Blend>& blend,
    std::vector<bool>& reached
) {
    const std::vector<bool> sources = reached;
    uint32_t filled = 0;
    for (uint32_t cz = 0; cz < grid.z; ++cz) {
        for (uint32_t cy = 0; cy < grid.y; ++cy) {
            for (uint32_t cx = 0; cx < grid.x; ++cx) {
                const size_t cell = indexOf(grid, cx, cy, cz);
                if (sources[cell]) continue;
                const auto from = sourcesBeside(grid, sources, walls, cx, cy, cz);
                if (from.empty()) continue;

                float total = 0.0f;
                for (const auto& [n, openness] : from) total += openness;
                for (const auto& [n, openness] : from) {
                    for (const auto& [source, weight] : blend[n]) blend[cell][source] += weight * openness / total;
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
    const std::vector<ProbeWalls>& walls,
    const glm::uvec3& grid
) {
    const size_t cells = static_cast<size_t>(grid.x) * grid.y * grid.z;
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

    // One cell of spread a round. Once no way is open to what is left, the walls no longer count.
    std::vector<bool> reached = trusted;
    std::vector<ProbeWalls> closed = walls;
    uint32_t filled = 0;
    while (filled < refused) {
        const uint32_t spread = spreadOneCell(grid, closed, blend, reached);
        filled += spread;
        if (spread > 0) continue;
        if (closed.empty()) break;
        closed.clear();
    }

    std::vector<ProbeFill> fills;
    fills.reserve(filled);
    for (size_t i = 0; i < cells; ++i) {
        if (trusted[i] || blend[i].empty()) continue;
        fills.push_back({static_cast<uint32_t>(i), {blend[i].begin(), blend[i].end()}});
    }
    return fills;
}

namespace {

constexpr uint32_t NO_ONE = UINT32_MAX;

// Whose light each probe holds: its own, or that of the one it is filled from. A blend is no one's.
std::vector<uint32_t> soleSources(size_t probes, const std::vector<ProbeFill>& fills) {
    std::vector<uint32_t> holds(probes);
    std::iota(holds.begin(), holds.end(), 0u);
    for (const ProbeFill& fill : fills) holds[fill.cell] = fill.sources.size() == 1 ? fill.sources.front().first : NO_ONE;
    return holds;
}

} // namespace

std::vector<glm::uvec4> wallsByCell(
    const std::vector<ProbeWalls>& walls,
    const std::vector<ProbeFill>& fills,
    const glm::uvec3& grid
) {
    const std::vector<uint32_t> holds = soleSources(walls.size(), fills);
    const uint32_t strides[]          = {1, grid.x, grid.x * grid.y};
    std::vector<ProbeWalls> own       = walls;
    for (uint32_t probe = 0; probe < walls.size(); ++probe) {
        const uint32_t source = holds[probe];
        if (source == probe || source == NO_ONE) continue;
        for (int axis = 0; axis < 3; ++axis) {
            const size_t next = static_cast<size_t>(probe) + strides[axis];
            if (next >= walls.size() || holds[next] != source + strides[axis]) continue;
            own[probe].place[axis]  = walls[source].place[axis];
            own[probe].closes[axis] = walls[source].closes[axis];
        }
    }

    std::vector<glm::uvec4> cells(walls.size(), glm::uvec4(0));
    for (uint32_t cell = 0; cell < walls.size(); ++cell) {
        const glm::uvec3 least(cell % grid.x, cell / grid.x % grid.y, cell / strides[2]);
        for (int axis = 0; axis < 3; ++axis) {
            if (least[axis] + 1 >= grid[axis]) continue;
            const int second = (axis + 1) % 3;
            const int third  = (axis + 2) % 3;
            uint32_t ways = 0;
            glm::u8vec2 most(0);  // How sharply the wall that parts most does so, and where it stands.
            bool parts = false;
            for (uint32_t way = 0; way < 4; ++way) {
                const uint32_t beside = least[second] + 1 < grid[second] ? (way & 1u) * strides[second] : 0u;
                const uint32_t above  = least[third] + 1 < grid[third] ? (way >> 1) * strides[third] : 0u;
                const uint32_t probe  = cell + beside + above;
                const uint32_t next   = probe + strides[axis];
                const uint8_t closes  = own[probe].closes[axis];
                ways |= static_cast<uint32_t>(closes) << (8 * way);
                if (closes > most.x) most = {closes, own[probe].place[axis]};
                // The ways beside its two ends have to be walled alike too, or the wall between keeps the look-up off the row that is not.
                parts = parts || holds[probe] == NO_ONE || holds[probe] != holds[next]
                    || own[probe].closes[second] != own[next].closes[second] || own[probe].closes[third] != own[next].closes[third];
            }
            if (!parts) continue;
            cells[cell][axis] = ways;
            cells[cell].w |= static_cast<uint32_t>(most.y) << (8 * axis);
        }
    }
    return cells;
}

} // namespace Vkm::Engine
