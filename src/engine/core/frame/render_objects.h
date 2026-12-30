#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"
#include "base/math/aabb.h"
#include "core/frame/water/iced_water.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief What one object is drawn with: its geometry, its material and color, and its pose, as handles the backend resolves.
 */
struct ObjectDraw {
    static constexpr uint32_t MAX_WATERS = 0xFFFFu;  ///< The most Waters drawn as water, as ObjectDraw::water has 16 bits.

    MeshHandle     mesh;  ///< The Mesh's handle, or the level of detail chosen; across a hand-over, the one fading out (ObjectFade).
    MaterialHandle material;

    uint32_t skinCount = 0;  ///< Bones in its slice of RenderView::SceneLists::skinMatrices; 0 draws it unskinned, in bind pose.

    uint16_t water = 0;  ///< 1 + its Water's place in RenderObjects::waters, 0 for none. A posed mesh is never water.

    float sway = 0.0f;  ///< Its material's (MaterialAsset::sway), so how far the wind bends it. 0 for water, a viewmodel and a skinned mesh.

    bool viewmodel = false;  ///< Drawn through CameraData::viewmodelViewProjection.

    bool fixed = false;  ///< A mesh the cull can keep: not movable (Mesh::movable), not skinned, not moved by waves and not a viewmodel. While RenderObjects::fixedSerial holds, only its level of detail changes.

    glm::vec3 color{1.0f};  ///< Its Mesh::color, white for whatever has no Mesh.

    /// Whether the reflection probes and the irradiance volume picture it: what never moves, and water as it lies without its waves.
    bool inCaptures() const { return fixed || water != 0; }

    /// Whether rain, snow and fog stop at it: they pass a figure and what sways, in still air too.
    bool stopsWeather() const { return skinCount == 0 && sway <= 0.0f; }

    bool operator==(const ObjectDraw& other) const {
        return mesh == other.mesh && material == other.material && skinCount == other.skinCount
            && water == other.water && sway == other.sway && viewmodel == other.viewmodel && fixed == other.fixed && color == other.color;
    }

    bool operator!=(const ObjectDraw& other) const { return !(*this == other); }
};

/// A coarser mesh of an object (RenderObjects::levels).
struct ObjectLevel {
    MeshHandle mesh;
    float      from = 0.0f;  ///< Meters from the eye past which it is drawn, at MeshAsset::REFERENCE_P11.

    bool operator==(const ObjectLevel& other) const { return mesh == other.mesh && from == other.from; }
};

/**
 * @brief How the eye draws an object on a share of its samples: across a hand-over between two levels of detail, as it shrinks toward the screen-size cull, or as a plant nears its layer's reach.
 *
 * A hand-over's two levels read one pattern, so together they cover each sample at most once.
 */
struct ObjectFade {
    MeshHandle next;           ///< The level fading in; null outside a hand-over.
    float      amount = 0.0f;  ///< The share of its samples ObjectDraw::mesh gives up; 0 draws it whole.
    float      taken  = 0.0f;  ///< The share `next` takes of them: all of `amount` unless the object fades out.
};

/**
 * @brief Every object the frame can draw, written once by the cull, and the lists of what each reader draws.
 *
 * An object's index is its place this frame: the plants' slots (TerrainFrame::plants), the terrains' chunks, then each Mesh from Visibility::meshFirst. The per-object arrays are parallel, in pages that never move as they grow; an index no list names holds stale data.
 */
struct RenderObjects {
    PagedArray<glm::mat4>  models;  ///< World matrices.
    PagedArray<Math::AABB> bounds;  ///< World boxes, posed for a posed mesh.
    PagedArray<ObjectDraw> draws;

    std::vector<IcedWater> waters;  ///< Every Water, in its storage's order.

    PagedArray<uint32_t> skinFirst;  ///< Per object: where its bones start in RenderView::SceneLists::skinMatrices; 0 when ObjectDraw::skinCount is.

    PagedArray<uint64_t> keys;  ///< Per object: what names it whatever its index (docs/render/visibility.md, "What it produces").

    PagedArray<MeshHandle> bases;  ///< Per object: the mesh it was given, not the level drawn. What is baked from its shape is baked from this one.

    PagedArray<std::vector<ObjectLevel>> levels;  ///< Per object: a fixed one's coarser meshes the eye picks among, near to far; none for one that moves or draws its mesh alone.

    PagedArray<ObjectFade> fades;  ///< Per object: how the eye fades it, right each frame for what the camera sees. Not a change (`changed`): only the eye's draws read it.

    std::vector<uint32_t> visible;  ///< The objects the camera sees, in ascending order.

    std::vector<uint32_t> scene;  ///< Every drawn object but those that only the eye sees, for shadows and captures: the fixed casters, then the other casters, then the rest, each run in object order.

    uint32_t fixedCasterCount = 0;  ///< How many of `scene` are fixed and cast a shadow: its first run.
    uint32_t casterCount      = 0;  ///< How many of `scene` cast a shadow: its first two runs.

    bool windy = false;  ///< Whether a wind blows in this frame and bends what sways (ObjectDraw::sway).

    std::vector<uint32_t> swaying;  ///< The fixed casters that a wind bends in this frame, in object order; empty in still air. What is baked finds them in the first run of `scene` as ever, and a shadow that is kept from frame to frame leaves them out.

    std::vector<uint32_t> viewmodels;  ///< Those of `visible` that are parts of a viewmodel.

    std::vector<uint32_t> viewmodelCasters;  ///< What casts on them under the sun and is not fixed; empty while they are. First the parts of a viewmodel, in view or not, which cast on nothing else and are not in `scene`. Then the second run of `scene`, without the body that the eye does not see (SeenBy::AllButEye), and `swaying`.

    std::vector<uint32_t> changed;  ///< The objects whose columns differ from the last frame's, or that are gone or cast otherwise, in object order; empty while allChanged (docs/render/visibility.md, "What it produces").

    std::vector<uint32_t> remade;  ///< Those of `changed` that differ in more than their place, pose and color, and every fixed one that changed.

    bool allChanged = true;  ///< Every object may differ from the last frame's: the world was replaced, the frame before published none, or a fixed object moved. A copy is rebuilt whole.

    uint64_t fixedSerial = 0;  ///< Moves each frame in which a fixed object changed in more than its level of detail, or allChanged holds. `remade` names the fixed ones that drew another level or were given others (docs/render/visibility.md, What it produces).

    uint64_t serial = 0;  ///< Counts the frames the cull wrote; `changed` is against the one before.

    /// Whether `changed` says all that differs from frame @p seen, so a copy kept as of that frame takes the changed objects alone.
    bool followsOn(uint64_t seen) const { return !allChanged && serial == seen + 1; }

    /// Whether the wind bends object @p object in this frame, so that its shadow is drawn anew.
    bool swaysNow(uint32_t object) const { return windy && draws[object].sway > 0.0f; }

    static constexpr float GROUND_EDGE = 4.0f;  ///< From this width on, along X and along Z, what may move is ground too, in meters.

    /**
     * @brief Whether object @p object is ground, on which puddles stand: what is fixed, and what is wide.
     *
     * Puddles lie still in the world, so they would slide over a small thing that moves.
     */
    bool isGround(uint32_t object) const {
        const glm::vec3 size = bounds[object].max - bounds[object].min;
        return draws[object].fixed || std::min(size.x, size.z) >= GROUND_EDGE;
    }

    /// The mesh fixed object @p object draws @p distance meters from the eye at MeshAsset::REFERENCE_P11, as the eye picks it.
    const MeshHandle& meshAt(uint32_t object, float distance) const {
        const MeshHandle* mesh = &bases[object];
        for (const ObjectLevel& level : levels[object]) {
            if (distance <= level.from) break;
            mesh = &level.mesh;
        }
        return *mesh;
    }

    /// How many of the scene's meshes that touch @p box the probes and the volume leave out (ObjectDraw::inCaptures).
    size_t leftOutIn(const Math::AABB& box) const {
        size_t count = 0;
        for (const uint32_t object : scene) {
            if (!draws[object].inCaptures() && bounds[object].meets(box)) ++count;
        }
        return count;
    }
};

} // namespace Vkm::Engine
