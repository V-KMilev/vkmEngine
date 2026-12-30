// A probe the bake refused becomes a fixed blend of the trusted probes around it.

#include <map>
#include <vector>

#include <glm/glm.hpp>

#include "system/render/probe_fill.h"
#include "system/render/probe_walls.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::map<uint32_t, std::map<uint32_t, float>> blends(const std::vector<ProbeFill>& fills) {
    std::map<uint32_t, std::map<uint32_t, float>> out;
    for (const ProbeFill& fill : fills) {
        for (const auto& [source, weight] : fill.sources) out[fill.cell][source] = weight;
    }
    return out;
}

std::vector<ProbeWalls> noWalls(const std::vector<bool>& trusted) {
    return std::vector<ProbeWalls>(trusted.size());
}

// Closes the way ahead of @p probe along X, by a wall at @p place.
void close(ProbeWalls& probe, uint8_t place) {
    probe.place.x  = place;
    probe.closes.x = 255;
}

} // namespace

TEST("probeFillWeights blends each refused probe from the trusted ones nearest it, and fills nothing where it cannot") {
    // Along a row: trusted at both ends, three refused between.
    const std::vector<bool> row = {true, false, false, false, true};
    const std::vector<ProbeFill> fills = probeFillWeights(row, noWalls(row), {5, 1, 1});

    // One fill a refused cell, in cell order; the middle one is reached from both ends.
    REQUIRE(fills.size() == 3);
    CHECK(fills[0].cell == 1);
    CHECK(fills[1].cell == 2);
    CHECK(fills[2].cell == 3);
    const auto blend = blends(fills);
    CHECK(blend.at(1) == (std::map<uint32_t, float>{{0, 1.0f}}));
    CHECK(blend.at(3) == (std::map<uint32_t, float>{{4, 1.0f}}));
    CHECK(blend.at(2) == (std::map<uint32_t, float>{{0, 0.5f}, {4, 0.5f}}));

    // A cube with one trusted corner: every other cell takes that corner alone.
    std::vector<bool> cube(27, false);
    cube[0] = true;
    const std::vector<ProbeFill> fromCorner = probeFillWeights(cube, noWalls(cube), {3, 3, 3});
    CHECK(fromCorner.size() == 26);
    bool allCorner = true;
    for (const ProbeFill& fill : fromCorner) {
        float sum = 0.0f;
        for (const auto& [source, weight] : fill.sources) {
            allCorner = allCorner && source == 0;
            sum += weight;
        }
        CHECK_NEAR(sum, 1.0f, 1e-6f);
    }
    CHECK(allCorner);

    // Neighbors along every axis count: X fastest, then Y, then Z.
    std::vector<bool> slab(8, false);
    slab[1] = true;  // (1, 0, 0)
    slab[2] = true;  // (0, 1, 0)
    slab[4] = true;  // (0, 0, 1)
    const auto corner = blends(probeFillWeights(slab, noWalls(slab), {2, 2, 2}));
    CHECK(corner.at(0) == (std::map<uint32_t, float>{{1, 1.0f / 3.0f}, {2, 1.0f / 3.0f}, {4, 1.0f / 3.0f}}));

    // All trusted, none trusted, a verdict of the wrong size, and no grid.
    CHECK(probeFillWeights(std::vector<bool>(8, true), {}, {2, 2, 2}).empty());
    CHECK(probeFillWeights(std::vector<bool>(8, false), {}, {2, 2, 2}).empty());
    CHECK(probeFillWeights(std::vector<bool>{true, false, true}, {}, {2, 2, 2}).empty());
    CHECK(probeFillWeights({}, {}, {0, 0, 0}).empty());
}

TEST("a refused probe takes no light through a wall, unless nothing else reaches it") {
    // Along a row: a wall between the first two, so the refused ones are all lit from the far end.
    const std::vector<bool> row   = {true, false, false, true};
    std::vector<ProbeWalls> walls = noWalls(row);
    close(walls[0], 128);
    const auto oneSided = blends(probeFillWeights(row, walls, {4, 1, 1}));
    CHECK(oneSided.at(1) == (std::map<uint32_t, float>{{3, 1.0f}}));
    CHECK(oneSided.at(2) == (std::map<uint32_t, float>{{3, 1.0f}}));

    // Shut off from both ends, they take the nearest after all.
    close(walls[2], 128);
    const auto shut = blends(probeFillWeights(row, walls, {4, 1, 1}));
    CHECK(shut.at(1) == (std::map<uint32_t, float>{{0, 1.0f}}));
    CHECK(shut.at(2) == (std::map<uint32_t, float>{{3, 1.0f}}));

    // Of two ways, the one more closed gives less.
    const std::vector<bool> between = {true, false, true};
    std::vector<ProbeWalls> partly  = noWalls(between);
    partly[0].closes.x = 204;
    CHECK(blends(probeFillWeights(between, partly, {3, 1, 1})).at(1) == (std::map<uint32_t, float>{{0, 1.0f / 6.0f}, {2, 5.0f / 6.0f}}));

    // On the face of a wall that one end sees, it takes that end alone, though the other is open to it.
    std::vector<ProbeWalls> face = noWalls(between);
    close(face[0], 255);
    CHECK(blends(probeFillWeights(between, face, {3, 1, 1})).at(1) == (std::map<uint32_t, float>{{0, 1.0f}}));
    face = noWalls(between);
    close(face[1], 0);
    CHECK(blends(probeFillWeights(between, face, {3, 1, 1})).at(1) == (std::map<uint32_t, float>{{2, 1.0f}}));
}

TEST("a look-up meets no wall before a probe that is filled from the other side of it, and the walls of that side beside it") {
    // Two rows of three, the lower ones under the ground, which shuts every way down to them.
    const glm::uvec3 grid(3, 2, 1);
    const std::vector<bool> trusted = {false, false, false, true, true, true};
    std::vector<ProbeWalls> walls   = noWalls(trusted);
    for (const int probe : {0, 1, 2}) {
        walls[probe].place.y  = 200;
        walls[probe].closes.y = 255;
    }
    const std::vector<glm::uvec4> open(6, glm::uvec4(0));
    CHECK(wallsByCell(walls, probeFillWeights(trusted, walls, grid), grid) == open);

    // A wall above the ground between the last two stands in the ground too: in all four ways along X, as the grid has no depth.
    close(walls[4], 128);
    std::vector<glm::uvec4> parted = open;
    for (const int cell : {1, 4}) parted[cell] = {0xFFFFFFFFu, 0u, 0u, 0x80u};
    CHECK(wallsByCell(walls, probeFillWeights(trusted, walls, grid), grid) == parted);
}
