#include "system/terrain/terrain_window.h"

#include <algorithm>

#include "vkm_log/assert.h"

#include "system/terrain/terrain_plants.h"

namespace Vkm::Engine {

namespace {

size_t indexIn(const GridRegion& square, int i, int j) {
    const bool inside = i >= square.i0 && i <= square.i1 && j >= square.j0 && j <= square.j1;
    VKM_ASSERT(inside, "a terrain window is read inside its square");
    const auto across = static_cast<size_t>(square.i1 - square.i0 + 1);
    return static_cast<size_t>(j - square.j0) * across + static_cast<size_t>(i - square.i0);
}

template <typename T>
std::vector<T> copyOf(const std::vector<T>& cells, uint32_t side, const GridRegion& square) {
    const auto across = static_cast<size_t>(square.i1 - square.i0 + 1);
    std::vector<T> copy;
    copy.reserve(static_cast<size_t>(square.cells()));
    for (int j = square.j0; j <= square.j1; ++j) {
        const T* row = cells.data() + static_cast<size_t>(j) * side + static_cast<size_t>(square.i0);
        copy.insert(copy.end(), row, row + across);
    }
    return copy;
}

} // namespace

TerrainWindow TerrainWindow::of(const TerrainAsset& terrain, const GridRegion& square) {
    const auto last = static_cast<int>(terrain.resolution) - 1;

    TerrainWindow window;
    window.square.i0  = std::max(square.i0, 0);
    window.square.j0  = std::max(square.j0, 0);
    window.square.i1  = std::min(square.i1, last);
    window.square.j1  = std::min(square.j1, last);
    window.resolution = terrain.resolution;
    window.size       = terrain.size;
    window.heights    = copyOf(terrain.heights, terrain.resolution, window.square);
    window.layers.resize(terrain.foliage.size());
    for (size_t l = 0; l < terrain.foliage.size(); ++l) {
        const TerrainFoliage& foliage = terrain.foliage[l];
        Layer& layer = window.layers[l];
        layer.perSquareMeter = foliage.perSquareMeter;
        layer.minScale       = foliage.minScale;
        layer.maxScale       = foliage.maxScale;
        layer.seed           = foliage.seed;
        if (!TerrainPlants::grows(terrain, l)) continue;
        layer.density = copyOf(foliage.density, terrain.resolution, window.square);
    }
    return window;
}

float TerrainWindow::height(int i, int j) const {
    return heights[indexIn(square, i, j)];
}

uint8_t TerrainWindow::density(size_t layer, int i, int j) const {
    return layers[layer].density[indexIn(square, i, j)];
}

float TerrainWindow::heightAt(float x, float z) const {
    return TerrainSurface::heightAt(resolution, size, x, z, [&](int i, int j) { return height(i, j); });
}

glm::vec3 TerrainWindow::normalAt(int i, int j) const {
    return TerrainSurface::normalAt(resolution, size, i, j, [&](int a, int b) { return height(a, b); });
}

} // namespace Vkm::Engine
