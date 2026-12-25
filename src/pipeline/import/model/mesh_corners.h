#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "resource/asset/mesh_asset.h"

/// What both model readers use to build a mesh from the corners of its triangles.
namespace Vkm::Engine::ModelReaders {

/// The name of a mesh in the log, with its index in the file.
std::string meshLabel(const std::string& ref, size_t index);

/// One bone that moves a vertex, with its weight.
struct VertexInfluence {
    uint16_t bone   = 0;
    float    weight = 0.0f;
};

/**
 * @brief Store the influences of one vertex in the four bytes of a SkinVertex.
 *
 * The strongest four are kept, scaled so that their bytes add up to exactly 255.
 *
 * @param influences The influences of the vertex, in any order. Their weights need not add up to 1. The list is sorted and shortened.
 * @return The four bones and their weights; all weights are 0 when nothing influences the vertex.
 */
SkinVertex quantizeInfluences(std::vector<VertexInfluence>& influences);

/**
 * @brief A mesh as three corners for each triangle, before it has tangents and before equal corners are joined.
 */
struct Corners {
    std::vector<Vertex>     vertices;             ///< A normal or a tangent of length zero is one that the file lacks.
    std::vector<SkinVertex> skin;                 ///< Empty, or one entry for each vertex.
    bool                    hasUVs      = false;
    bool                    hasTangents = false;  ///< Whether the file has tangents.
};

/**
 * @brief Give @p corners the normals and tangents that they lack, and join those with the same vertex and skin data into a mesh with an index buffer.
 *
 * A lacking normal becomes the triangle's. A lacking tangent follows the texture, or is any direction across the normal where the texture gives none. The shaders divide by the length of both, so neither may stay zero. The vertices are in the order in which they first appear, and the triangles keep the order of the file.
 *
 * @param corners The triangles. They are used up.
 * @param mesh The mesh's name in the log.
 * @return The mesh, without bounds and without a rig.
 */
MeshAsset weldCorners(Corners corners, const std::string& mesh);

/// What was dropped or repaired in a mesh's skin, reported once for each mesh.
struct SkinReport {
    unsigned outOfRange = 0;  ///< Influences of a joint that the skin does not have.
    unsigned unweighted = 0;  ///< Vertices without any influence.
};

/// Log the counts in @p report for @p mesh.
void logSkinReport(const SkinReport& report, const std::string& mesh);

} // namespace Vkm::Engine::ModelReaders
