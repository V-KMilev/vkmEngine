#include "system/terrain/terrain_plants.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <glm/gtc/constants.hpp>

#include "base/fnv1a.h"
#include "system/terrain/terrain_window.h"

namespace Vkm::Engine::TerrainPlants {

namespace {

// The same on every machine.
uint32_t hash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

float squareRandom(uint32_t square, uint32_t seed, uint32_t k) {
    return static_cast<float>(hash(square, seed, k) >> 8) * (1.0f / 16777216.0f);
}

// Up to FULL_SQUARE.
template <typename DensityOf>
uint32_t paintOf(uint32_t i, uint32_t j, const DensityOf& densityOf) {
    return uint32_t{densityOf(i, j)} + densityOf(i + 1, j) + densityOf(i, j + 1) + densityOf(i + 1, j + 1);
}

void growSquare(
    const TerrainWindow& window,
    uint32_t layer,
    uint32_t i,
    uint32_t j,
    float full,
    float share,
    std::vector<Plant>& out
) {
    const TerrainWindow::Layer& foliage = window.layers[layer];
    const uint32_t side = window.resolution;

    const auto densityOf = [&](uint32_t a, uint32_t b) {
        return window.density(layer, static_cast<int>(a), static_cast<int>(b));
    };
    // As many as the square's share asks, the fraction left to chance.
    const float expected = static_cast<float>(paintOf(i, j, densityOf)) / FULL_SQUARE * full * share;
    if (!(expected > 0.0f)) return;
    const uint32_t square = j * side + i;
    const uint32_t seed   = foliage.seed;
    const float whole = std::floor(expected);
    const bool extra = squareRandom(square, seed, 0) < expected - whole;
    const uint32_t count = static_cast<uint32_t>(whole) + (extra ? 1u : 0u);
    const float spacing = window.spacing();
    const float half    = 0.5f * window.size;
    for (uint32_t k = 0; k < count; ++k) {
        const uint32_t first = 1 + k * 4;
        const float x     = (static_cast<float>(i) + squareRandom(square, seed, first)) * spacing - half;
        const float z     = (static_cast<float>(j) + squareRandom(square, seed, first + 1)) * spacing - half;
        const float turn  = squareRandom(square, seed, first + 2) * glm::two_pi<float>();
        const float grown = squareRandom(square, seed, first + 3);
        const float scale = foliage.minScale + (foliage.maxScale - foliage.minScale) * grown;
        // glm::translate * rotate about Y * scale, written out.
        const float c = std::cos(turn) * scale;
        const float s = std::sin(turn) * scale;
        glm::mat4 local(1.0f);
        local[0] = glm::vec4(c, 0.0f, -s, 0.0f);
        local[1] = glm::vec4(0.0f, scale, 0.0f, 0.0f);
        local[2] = glm::vec4(s, 0.0f, c, 0.0f);
        local[3] = glm::vec4(x, window.heightAt(x, z), z, 1.0f);
        out.push_back({layer, local});
    }
}

} // namespace

void grow(
    const TerrainWindow& window,
    float share,
    uint32_t i0,
    uint32_t i1,
    uint32_t j0,
    uint32_t j1,
    std::vector<Plant>& out
) {
    const uint32_t side = window.resolution;
    const float    area = window.spacing() * window.spacing();
    for (uint32_t layer = 0; layer < window.layers.size(); ++layer) {
        const TerrainWindow::Layer& foliage = window.layers[layer];
        if (foliage.density.empty()) continue;
        const float full = foliage.perSquareMeter * area;
        for (uint32_t j = j0; j < std::min(j1, side - 1); ++j) {
            for (uint32_t i = i0; i < std::min(i1, side - 1); ++i) {
                growSquare(window, layer, i, j, full, share, out);
            }
        }
    }
}

bool grows(const TerrainAsset& terrain, size_t layer) {
    const TerrainFoliage& foliage = terrain.foliage[layer];
    const bool painted = foliage.density.size() == terrain.vertexCount();
    return painted && !foliage.parts.empty() && foliage.perSquareMeter > 0.0f;
}

uint64_t paintIn(const TerrainAsset& terrain, size_t layer, uint32_t i0, uint32_t i1, uint32_t j0, uint32_t j1) {
    if (!terrain.hasValidGrid()) return 0;
    const uint32_t side = terrain.resolution;
    const std::vector<uint8_t>& density = terrain.foliage[layer].density;
    if (density.size() != static_cast<size_t>(side) * side) return 0;
    const auto densityOf = [&](uint32_t a, uint32_t b) { return density[static_cast<size_t>(b) * side + a]; };
    uint64_t paint = 0;
    for (uint32_t j = j0; j < std::min(j1, side - 1); ++j) {
        for (uint32_t i = i0; i < std::min(i1, side - 1); ++i) paint += paintOf(i, j, densityOf);
    }
    return paint;
}

double fullDraws(const TerrainAsset& terrain, size_t layer) {
    const TerrainFoliage& foliage = terrain.foliage[layer];
    if (!terrain.hasValidGrid() || !grows(terrain, layer)) return 0.0;
    const float area = terrain.spacing() * terrain.spacing();
    return static_cast<double>(foliage.perSquareMeter * area) * static_cast<double>(foliage.parts.size());
}

float shareOf(double expected) {
    if (!std::isfinite(expected)) return 0.0f;
    const auto budget = static_cast<double>(MAX_PLANT_DRAWS);
    return expected > budget ? static_cast<float>(budget / expected) : 1.0f;
}

uint64_t scatterKey(const TerrainFoliage& layer, uint64_t seed) {
    const std::array<uint64_t, 6> read = {
        layer.parts.empty() ? 0u : 1u,
        layer.density.size(),
        glm::floatBitsToUint(layer.perSquareMeter),
        glm::floatBitsToUint(layer.minScale),
        glm::floatBitsToUint(layer.maxScale),
        layer.seed,
    };
    return fnv1a64Words(read.data(), read.size(), seed);
}

} // namespace Vkm::Engine::TerrainPlants
