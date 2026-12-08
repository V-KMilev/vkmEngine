#include "resource/asset/terrain_asset.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include <glm/ext/scalar_integer.hpp>

namespace Vkm::Engine {

namespace {

using Shares = std::array<float, TerrainAsset::WEIGHTS_PER_VERTEX>;

struct Blend {
    std::array<size_t, 4> at;
    std::array<float, 4>  share;
};

// The four vertices round a point of a grid `from` vertices a side, each with its share, as a texture is filtered between texels.
Blend blendAt(float gx, float gz, size_t from) {
    const size_t i0 = std::min(static_cast<size_t>(gx), from - 2);
    const size_t j0 = std::min(static_cast<size_t>(gz), from - 2);
    const float  fx = gx - static_cast<float>(i0);
    const float  fz = gz - static_cast<float>(j0);
    const size_t v  = j0 * from + i0;
    return {{v, v + 1, v + from, v + from + 1}, {(1 - fx) * (1 - fz), fx * (1 - fz), (1 - fx) * fz, fx * fz}};
}

Shares mixShares(const Blend& blend, const std::vector<uint8_t>& weights) {
    Shares mix{};
    for (size_t n = 0; n < blend.at.size(); ++n) {
        const uint8_t* neighbor = &weights[blend.at[n] * TerrainAsset::WEIGHTS_PER_VERTEX];
        for (size_t c = 0; c < mix.size(); ++c) mix[c] += blend.share[n] * neighbor[c];
    }
    return mix;
}

void blendShares(const Blend& blend, const std::vector<uint8_t>& weights, uint8_t* shares) {
    const Shares mix = mixShares(blend, weights);
    int total = 0;
    for (size_t c = 0; c < mix.size(); ++c) {
        shares[c] = static_cast<uint8_t>(std::lround(mix[c]));
        total    += shares[c];
    }
    uint8_t& most = shares[std::distance(mix.begin(), std::max_element(mix.begin(), mix.end()))];
    most = static_cast<uint8_t>(std::clamp(most + 255 - total, 0, 255));
}

uint8_t blendDensity(const Blend& blend, const std::vector<uint8_t>& density) {
    float value = 0.0f;
    for (size_t n = 0; n < blend.at.size(); ++n) value += blend.share[n] * density[blend.at[n]];
    return static_cast<uint8_t>(std::lround(value));
}

} // namespace

bool TerrainAsset::validResolution(uint32_t resolution) {
    if (resolution < MIN_RESOLUTION || resolution > MAX_RESOLUTION) return false;
    return glm::isPowerOfTwo(resolution - 1);
}

bool TerrainAsset::hasValidGrid() const {
    return validResolution(resolution) && heights.size() == vertexCount()
        && weights.size() == vertexCount() * WEIGHTS_PER_VERTEX;
}

float TerrainAsset::heightAt(float x, float z) const {
    if (resolution < 2 || heights.size() < vertexCount()) return 0.0f;
    const auto heightOf = [&](int i, int j) { return heights[static_cast<size_t>(j) * resolution + i]; };
    return TerrainSurface::heightAt(resolution, size, x, z, heightOf);
}

std::optional<uint32_t> TerrainAsset::strongestLayerAt(float x, float z) const {
    if (!findTerrainFault(*this).empty()) return std::nullopt;
    const float last = static_cast<float>(resolution - 1);
    const float gx   = std::clamp((x / size + 0.5f) * last, 0.0f, last);
    const float gz   = std::clamp((z / size + 0.5f) * last, 0.0f, last);
    const Shares shares = mixShares(blendAt(gx, gz, resolution), weights);
    const auto strongest = std::max_element(shares.begin(), shares.end());
    return static_cast<uint32_t>(std::distance(shares.begin(), strongest));
}

bool TerrainAsset::resample(uint32_t to) {
    if (!validResolution(to) || !hasValidGrid()) return false;
    if (to == resolution) return true;

    const size_t from  = resolution;
    const size_t side  = to;
    const float  scale = static_cast<float>(from - 1) / static_cast<float>(to - 1);

    std::vector<float>                newHeights(side * side);
    std::vector<uint8_t>              newWeights(side * side * WEIGHTS_PER_VERTEX);
    std::vector<std::vector<uint8_t>> newDensity(foliage.size());
    for (size_t f = 0; f < foliage.size(); ++f) {
        if (foliage[f].density.size() == vertexCount()) newDensity[f].resize(side * side);
    }
    for (size_t j = 0; j < side; ++j) {
        for (size_t i = 0; i < side; ++i) {
            const size_t v    = j * side + i;
            const float x     = (static_cast<float>(i) / static_cast<float>(to - 1) - 0.5f) * size;
            const float z     = (static_cast<float>(j) / static_cast<float>(to - 1) - 0.5f) * size;
            const Blend blend = blendAt(static_cast<float>(i) * scale, static_cast<float>(j) * scale, from);
            newHeights[v] = heightAt(x, z);
            blendShares(blend, weights, &newWeights[v * WEIGHTS_PER_VERTEX]);
            for (size_t f = 0; f < foliage.size(); ++f) {
                if (!newDensity[f].empty()) newDensity[f][v] = blendDensity(blend, foliage[f].density);
            }
        }
    }
    resolution = to;
    heights    = std::move(newHeights);
    weights    = std::move(newWeights);
    for (size_t f = 0; f < foliage.size(); ++f) foliage[f].density = std::move(newDensity[f]);
    return true;
}

glm::vec3 TerrainAsset::normalAt(int i, int j) const {
    if (resolution < 2 || heights.size() < vertexCount()) return {0.0f, 1.0f, 0.0f};
    const auto heightOf = [&](int a, int b) { return heights[static_cast<size_t>(b) * resolution + a]; };
    return TerrainSurface::normalAt(resolution, size, i, j, heightOf);
}

void TerrainAsset::forEachReference(
    const std::function<void(MaterialHandle)>& material,
    const std::function<void(MeshHandle)>& mesh
) const {
    for (const MaterialHandle& layer : layers) {
        if (layer) material(layer);
    }
    for (const TerrainFoliage& plant : foliage) {
        for (const TerrainPlantPart& part : plant.parts) {
            if (part.mesh) mesh(part.mesh);
            if (part.material) material(part.material);
        }
    }
}

std::string findTerrainFault(const TerrainAsset& terrain) {
    if (!TerrainAsset::validResolution(terrain.resolution)) {
        return "a resolution of " + std::to_string(terrain.resolution) + ", not 2^n + 1 within bounds";
    }
    if (!terrain.hasValidGrid()) return "its heights or its weights are not its grid's size";
    if (!std::isfinite(terrain.size) || terrain.size <= 0.0f) return "a size that is not a positive length";
    if (terrain.foliage.size() > TerrainAsset::MAX_FOLIAGE) {
        return std::to_string(terrain.foliage.size()) + " plant layers, past the "
            + std::to_string(TerrainAsset::MAX_FOLIAGE) + " a terrain may have";
    }
    return {};
}

} // namespace Vkm::Engine
