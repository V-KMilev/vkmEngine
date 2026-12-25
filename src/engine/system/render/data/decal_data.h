#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "ecs/component/effect/decal.h"

namespace Vkm::Engine {

/// A decal, laid out as a backend reads it whole: 16-byte rows, no padding.
struct DecalData {
    glm::vec4 toBox[3]{glm::vec4(1, 0, 0, 0), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, 1, 0)};  ///< The world-to-box rows: a world point p is at dot(row, vec4(p, 1)) in the unit cube.
    glm::vec4 tint{1.0f};        ///< Decal::color, and Decal::strength in w.
    float     angleFade = 0.0f;  ///< Decal::angleFade.
    uint32_t  material  = 0;     ///< Its material's place in DecalSet::materials.
    uint32_t  landsOn   = 0;     ///< Decal::landsOn as bits: 1 scenery, 2 what moves. 0 lands on nothing: a gap the backend skips.
    uint32_t  pad       = 0;

    /// Sets toBox to undo @p model, the box's world transform.
    void placeAt(const glm::mat4& model) {
        const glm::mat3 linear = glm::inverse(glm::mat3(model));
        const glm::vec3 at     = -(linear * glm::vec3(model[3]));
        for (int r = 0; r < 3; ++r) toBox[r] = glm::vec4(linear[0][r], linear[1][r], linear[2][r], at[r]);
    }
};

static_assert(sizeof(DecalData) == 80, "DecalData is read whole, as 5 rows of 16 bytes");

/// What a decal lands on as DecalData::landsOn's bits.
constexpr uint32_t surfaceBits(LandsOn lands) {
    switch (lands) {
        case LandsOn::Scenery: return 1u;
        case LandsOn::Movable: return 2u;
        default:               return 3u;
    }
}

/**
 * @brief The decals a view lays, as their owner keeps them between frames (DecalTable).
 *
 * A reader keeps the source and version it last took. At the same version it has them all; one version behind, it takes the records in [changedFirst, changedEnd); further behind, or of another source, all of them. The owner clears nothing for a reader, so any number of readers, each at its own pace, stay right.
 */
struct DecalSet {
    const std::vector<DecalData>*      records   = nullptr;  ///< In the order their Decals were added, so a later one lies over an earlier. Null for none.
    const std::vector<MaterialHandle>* materials = nullptr;  ///< By DecalData::material; a null handle is a place no record uses.
    uint32_t                           first     = 0;        ///< Where a reader starts drawing, or a few records on where its alignment asks: past Config::MAX_DECALS the oldest go undrawn.
    uint32_t                           laying    = 0;        ///< The records that land on something.

    Math::AABB bounds;       ///< Around the boxes of those records, or more: it grows with each record redone until the owner measures it again.
    float      size = 0.0f;  ///< The median of their boxes' widest world sides, as last measured; above 0 while `laying` is.

    uint64_t source       = 0;  ///< Which owner, and which of its worlds: another means nothing a reader took holds.
    uint64_t version      = 0;  ///< How many times the owner changed the records.
    uint32_t changedFirst = 0;  ///< The first record its last change rewrote.
    uint32_t changedEnd   = 0;  ///< One past the last.

    bool empty() const { return laying == 0; }

    /// The records drawn: from `first` to the end.
    uint32_t drawn() const { return records ? static_cast<uint32_t>(records->size()) - first : 0u; }
};

} // namespace Vkm::Engine
