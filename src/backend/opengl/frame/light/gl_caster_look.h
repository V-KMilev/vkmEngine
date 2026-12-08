#pragma once

#include <array>
#include <cstdint>
#include <cstring>

#include <glm/glm.hpp>

#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "base/fnv1a.h"
#include "core/frame/render_objects.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief What the casters of one mesh and material share: the copies their shadow is drawn from. Raster state that changes a caster's depth, such as a depth bias or a cull mode, must be hashed into it too.
 */
struct GLCasterLook {
    MeshHandle     mesh;
    MaterialHandle material;

    const GLMesh* shape = nullptr;  ///< The mesh's copy; null for one not up.
    uint64_t      drawn = 0;        ///< What signs them: a hash of that copy's upload and of what the material cuts.
    uint64_t      cuts  = 0;        ///< What the material cuts (GLMaterial::cut).
    bool          cut   = false;    ///< Whether the material cuts their shadow.

    /**
     * @brief Take the look of a caster drawn with @p drawing and @p cutBy, as the copies are now. What the last caster shares with it is not looked up again.
     *
     * @param drawing The mesh it draws.
     * @param cutBy   Its material.
     * @param mirror  The copies.
     */
    void follow(const MeshHandle& drawing, const MaterialHandle& cutBy, const GLAssetMirror& mirror) {
        if (drawing == mesh && cutBy == material) return;
        if (cutBy != material) {
            const GLMaterial* cutting = mirror.getMaterial(cutBy);
            material = cutBy;
            cut      = cutting && cutting->cutsItsShadow();
            cuts     = cutting ? cutting->cut() : 0;
        }
        if (drawing != mesh) {
            mesh  = drawing;
            shape = mirror.getMesh(drawing);
        }
        // By its upload, as the handle names the asset: a re-cook keeps that.
        const uint64_t from[2] = {shape ? shape->uploadId() : 0, cuts};
        drawn = fnv1a64Words(from, 2);
    }
};

/// @p hash continued by @p matrix: where a caster stands, or what a tile looks through.
inline uint64_t signMatrix(const glm::mat4& matrix, uint64_t hash = FNV1A_OFFSET_BASIS) {
    static_assert(sizeof(glm::mat4) == 8 * sizeof(uint64_t), "A matrix is eight words");
    std::array<uint64_t, 8> words;
    std::memcpy(words.data(), &matrix, sizeof(matrix));
    return fnv1a64Words(words.data(), words.size(), hash);
}

} // namespace Vkm::Engine
