#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"
#include "base/math/aabb.h"
#include "core/frame/terrain_frame.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "system/terrain/terrain_plants.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief What a terrain's plants are grown and drawn from, besides the painted density and the heights: each layer's parts, with their meshes' boxes and coarser levels, and what its paint asks.
 */
struct TerrainPlantLayers {
    /// A part of a layer's plant, whose mesh exists and has a box.
    struct Part {
        MeshHandle                           mesh;
        MaterialHandle                       material;
        glm::mat4                            local{1.0f};  ///< In its plant.
        Math::AABB                           bounds;       ///< The mesh's.
        float                                sway = 0.0f;  ///< Its material's (MaterialAsset::sway).
        std::array<MeshHandle, PLANT_LEVELS> levels{};     ///< Its mesh's coarser levels that are drawn, near to far.
        std::array<float, PLANT_LEVELS>      diagonals{};  ///< Where each begins, in the plant's diagonals from the eye.
    };

    struct Layer {
        std::vector<Part> parts;
        float             maxDistance = 0.0f;
        bool              castShadows = false;
        double            drawsAPaint = 0.0;  ///< The draws one unit of its paint asks (TerrainPlants::paintIn).
    };

    std::vector<Layer> layers;
    uint64_t           key = 0;  ///< Changes when a plant would grow or draw differently over the same density and heights.

    /// Reads @p terrain's layers and their meshes as they are now.
    static TerrainPlantLayers of(const TerrainAsset& terrain, const ResourceManager& resources);

    /// The draws @p paint asks, given each layer's paint.
    template<typename T>
    double drawsAt(const std::array<T, TerrainAsset::MAX_FOLIAGE>& paint) const {
        double ask = 0.0;
        for (size_t layer = 0; layer < layers.size(); ++layer) ask += static_cast<double>(paint[layer]) * layers[layer].drawsAPaint;
        return ask;
    }

    /// The draws @p plants make, a part each.
    uint32_t drawsOf(const std::vector<TerrainPlants::Plant>& plants) const;

    /// Writes @p plants' draws into @p group's run of @p slots, and what the cull reads of them into @p group.
    void write(
        const std::vector<TerrainPlants::Plant>& plants,
        TerrainPlantGroup& group,
        PagedArray<TerrainPlantDraw>& slots
    ) const;
};

} // namespace Vkm::Engine
