// Which casters each tile and cube face of GLShadowPlan holds, how large a tile is, and when one is drawn again.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "asset/gl_asset_mirror.h"
#include "core/frame/render_objects.h"
#include "frame/light/gl_shadow_block.h"
#include "frame/light/gl_shadow_plan.h"
#include "frame/light/gl_shadow_shape.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/scenery.h"
#include "render/opengl/shadow_plans.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a viewmodel's tile fits round every part of it, casting or not, with room past them for all that a lookup reads") {
    Stage stage;
    Lit lit;
    ListedWorld world;
    // A small caster above a part that casts none, farther from it than the caster is wide.
    const uint32_t sight = world.add({stage.shapes.cube, stage.solid, false, true, true});
    const uint32_t hand  = world.add({stage.shapes.cube, stage.solid, false, false, true});
    world.move(sight, {0.2f, 5.9f, 13.4f}, 0.02f);
    world.move(hand, {0.2f, 5.7f, 13.4f}, 0.05f);
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    REQUIRE(plan.jobs2D().back().casters == TileCasters::Viewmodel);

    const glm::mat4& lightVP = plan.jobs2D().back().lightVP;
    Math::AABB parts = Math::AABB::empty();
    for (const uint32_t o : {sight, hand}) parts.expand(Math::transform(lightVP, world.objects.bounds[o]));
    // A texel's width in clip space, across the tile and into its depth.
    const glm::mat4 rows = glm::transpose(lightVP);
    const float across   = 2.0f / static_cast<float>(plan.tileSizes().back());
    const float deep     = across * glm::length(glm::vec3(rows[2])) / glm::length(glm::vec3(rows[0]));
    // The compare follows the steepest receiver over the texels it reads.
    const glm::vec3 room     = SHADOW_RIM * glm::vec3(across, across, MAX_RECEIVER_SLOPE * deep);
    constexpr float ROUNDING = 1e-3f;
    for (int axis = 0; axis < 3; ++axis) {
        CHECK(parts.min[axis] >= room[axis] - 1.0f - ROUNDING);
        CHECK(parts.max[axis] <= 1.0f - room[axis] + ROUNDING);
    }
    const glm::vec3 span = parts.max - parts.min;
    CHECK(std::max(span.x, span.y) >= 2.0f - 2.0f * room.x - ROUNDING);
}

TEST("a viewmodel's tile fits the atlas beside the sun's and two spots that would each take the largest") {
    Stage stage;
    Lit lit;
    GLShadowAtlas atlas;
    atlas.init(GLShadowAtlas::sunLayerResolution(Lit::TILE_RES));
    LightData second = lit.lights()[1];
    second.entitySlot = 3;
    lit.lights().push_back(second);
    // The eye inside both cones' reach.
    lit.standAt({-4.0f, 4.0f, 6.0f});

    ListedWorld world(1, {stage.shapes.cube, stage.solid});
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    REQUIRE(plan.tileSizes() == std::vector<uint32_t>(MAX_SHADOW_CASTERS_2D, Lit::TILE_RES));
    CHECK(atlas.layout(plan.tileSizes()));

    const uint32_t held = world.add({stage.shapes.cube, stage.solid, false, true, true});
    world.move(held, {-4.0f, 3.9f, 5.5f}, 0.1f);
    world.next({held});
    lit.build(plan, world.objects, stage.mirror);
    REQUIRE(plan.jobs2D().back().casters == TileCasters::Viewmodel);
    CHECK(plan.tileSizes().size() == SHADOW_TILES_2D);
    CHECK(atlas.layout(plan.tileSizes()));
}

TEST("the spots and the lamps that get a tile or a cube keep it as the camera moves, whichever of them is nearest") {
    Stage stage;
    const ListedWorld world(1, {stage.shapes.cube, stage.solid});
    for (const size_t spotOrLamp : {1u, 2u}) {
        Lit lit;
        const LightData light = lit.lights()[spotOrLamp];
        lit.lights().resize(1);
        // There are two cubes, and two tiles beside the sun's: the light far off gets none.
        for (const glm::vec3& at : {glm::vec3(-3.0f, 6.0f, 0.0f), glm::vec3(3.0f, 6.0f, 0.0f), glm::vec3(0.0f, 6.0f, -40.0f)}) {
            lit.lights().push_back(light);
            lit.lights().back().position   = at;
            lit.lights().back().entitySlot = static_cast<uint32_t>(lit.lights().size());
        }
        GLShadowPlan plan;
        const auto slotsFrom = [&](float x) {
            lit.standAt({x, 6.0f, 14.0f});
            lit.build(plan, world.objects, stage.mirror);
            const LightSlots slots = plan.lightSlots();
            return std::vector<int>{slots[1], slots[2], slots[3]};
        };
        const std::vector<int> slots = slotsFrom(-1.0f);
        CHECK(slots[0] >= 0);
        CHECK(slots[1] >= 0);
        CHECK(slots[2] == -1);
        CHECK(slotsFrom(1.0f) == slots);
    }
}

TEST("a frame that changed no object culls no tile or face again, nor does a plan built again in one frame, as a warming slice's is") {
    Stage stage;
    Lit lit;
    ListedWorld world(64, {stage.shapes.cube, stage.solid});
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const size_t spot = plan.jobs2D().size() - 1;
    const std::vector<uint32_t> before = plan.batch2D(spot).order;
    REQUIRE(!before.empty());
    for (const bool slice : {true, false}) {
        if (!slice) world.next();
        // Moved away from every light without being named, so a new cull would drop them.
        for (uint32_t o = 0; o < 64; ++o) world.move(o, glm::vec3(500.0f));
        lit.build(plan, world.objects, stage.mirror);
        CHECK(plan.batch2D(spot).order == before);
    }
}
