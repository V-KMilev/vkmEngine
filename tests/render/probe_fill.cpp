// A probe the bake refused becomes a fixed blend of the trusted probes around it.

#include <map>
#include <vector>

#include "system/render/probe_fill.h"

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

} // namespace

TEST("probeFillWeights blends a refused probe from the trusted ones a round a cell away, its weights summing to one") {
    // Along a row: trusted at both ends, three refused between.
    const std::vector<bool> row = {true, false, false, false, true};
    const std::vector<ProbeFill> fills = probeFillWeights(row, {5, 1, 1});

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
    const std::vector<ProbeFill> fromCorner = probeFillWeights(cube, {3, 3, 3});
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
    const auto corner = blends(probeFillWeights(slab, {2, 2, 2}));
    CHECK(corner.at(0) == (std::map<uint32_t, float>{{1, 1.0f / 3.0f}, {2, 1.0f / 3.0f}, {4, 1.0f / 3.0f}}));
}

TEST("probeFillWeights finds nothing to repair in a grid all trusted, nothing to repair from in one none is, and nothing in a verdict of the wrong size") {
    CHECK(probeFillWeights(std::vector<bool>(8, true), {2, 2, 2}).empty());
    CHECK(probeFillWeights(std::vector<bool>(8, false), {2, 2, 2}).empty());
    CHECK(probeFillWeights(std::vector<bool>{true, false, true}, {2, 2, 2}).empty());
    CHECK(probeFillWeights({}, {0, 0, 0}).empty());
}
