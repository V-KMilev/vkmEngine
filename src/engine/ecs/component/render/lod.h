#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "base/reflect/reflect.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/// A coarser mesh, drawn from a given distance on.
struct LODLevel {
    AssetRef<MeshAsset> mesh;
    float               fromDistance = 0.0f;
};

/**
 * @brief Coarser meshes that take the place of the entity's Mesh as it gets farther away.
 *
 * Each is drawn until the fromDistance of the next.
 */
struct LOD {
    static inline const float    REFERENCE_P11    = glm::root_three<float>();  ///< projection[1][1], 1 / tan(30 degrees), for the vertical field of view of 60 degrees that the distances are meant for.
    static constexpr float       REFERENCE_HEIGHT = 1080.0f;                   ///< The height in pixels of the image the distances are meant for.
    static constexpr const char* LEVEL_MARK       = ":lod";                    ///< Stands between the name of the full mesh and the number of a level.

    std::vector<LODLevel> levels;

    float bias = 1.0f;

    /// How far away one pixel of the image the distances are meant for spans @p size meters: where a level whose error is that size starts.
    static float distanceSpanning(float size) { return size * (REFERENCE_HEIGHT * REFERENCE_P11 * 0.5f); }

    /**
     * @brief The name of the mesh that replaces another one at a level.
     *
     * @param base  The name of the full mesh.
     * @param level 1 is the first coarser one.
     * @return The name of the asset.
     */
    static std::string levelName(const std::string& base, uint32_t level) {
        return base + LEVEL_MARK + std::to_string(level);
    }

    /**
     * @brief The name of the full mesh that a name from levelName() was made of.
     *
     * @param name The name of any asset.
     * @return A view into @p name, empty when it names no level.
     */
    static std::string_view levelSource(std::string_view name) {
        const size_t mark = name.find(LEVEL_MARK);
        return mark == std::string_view::npos ? std::string_view() : name.substr(0, mark);
    }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::LODLevel)
    VKM_F(mesh, "The mesh it draws; none draws the Mesh's own")
    VKM_F(fromDistance, 0.0f, 100000.0f, "Drawn from this far out at a 60-degree field of view, until the next level's")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::LOD)
    VKM_F(levels, "Near to far; the Mesh draws before them all")
    VKM_F(bias, 0.1f, 4.0f, "Scales every level's range: above 1 keeps detail further out")
VKM_REFLECT_END()
