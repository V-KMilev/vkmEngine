// Which casters each tile and cube face of GLShadowPlan holds, how they group into runs, and when a tile is drawn again.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "asset/gl_asset_mirror.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "frame/light/gl_shadow_block.h"
#include "frame/light/gl_shadow_plan.h"
#include "frame/light/gl_shadow_shape.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/scenery.h"
#include "render/opengl/shadow_plans.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// The batch of @p plan's one spot light, whose tile comes after the sun's.
const ShadowCasterBatch& spotOf(const GLShadowPlan& plan) {
    return plan.batch2D(plan.jobs2D().size() - 1);
}

const glm::vec3 UNDER_SPOT(-4.0f, 0.0f, 0.0f);  ///< The middle of the spot's cone.

void raisePiece(Stage& stage) {
    stage.mirror.sync(RenderView{}, stage.resources);
    FrameJob& uploading = stage.mirror.uploadsJob();
    if (const std::optional<FrameJob::Piece> piece = uploading.next()) uploading.run(piece->least);
    stage.mirror.endFrame();
}

TextureHandle stripes(ResourceManager& resources) {
    return texture(resources, "test:stripes", 4, TextureUsage::Color, [](uint32_t x, uint32_t) {
        return glm::vec4(x % 2 == 0 ? 1.0f : 0.0f);
    });
}

} // namespace

TEST("an upload draws again the shadows of what it changed, though no object did: a caster's mesh, and a material that cuts one's shadow otherwise, but no other change of a material") {
    Stage stage;
    Lit lit;
    const auto signatureAfter = [&](const Listed& caster, auto&& upload) {
        ListedWorld world(64, caster);
        GLShadowPlan plan;
        lit.build(plan, world.objects, stage.mirror);
        REQUIRE(plan.layerJobs().empty() != caster.fixed);
        const size_t spot     = plan.jobs2D().size() - 1;
        const uint64_t before = plan.batch2D(spot).signature;
        REQUIRE(before != 0u);
        upload();
        world.next();
        lit.build(plan, world.objects, stage.mirror);
        const bool drawn = plan.batch2D(spot).signature != before;
        // The sun's layers hold fixed casters only.
        CHECK(plan.layerJobs().empty() != (drawn && caster.fixed));
        return drawn;
    };
    for (const bool fixed : {true, false}) {
        const Listed crate{stage.shapes.cube, stage.solid, fixed};
        const Listed bush{stage.shapes.cube, stage.leaf, fixed};
        CHECK(signatureAfter(crate, [&] { stage.upload(stage.shapes.cube); }));
        CHECK(!signatureAfter(crate, [&] { stage.upload(stage.solid); }));
        CHECK(signatureAfter(bush, [&] { stage.upload(stage.shapes.cube); }));
        CHECK(!signatureAfter(bush, [&] { stage.upload(stage.leaf); }));
        CHECK(!signatureAfter(bush, [&] { stage.edit(stage.leaf, [](MaterialAsset& look) { look.albedo.x *= 0.5f; }); }));
        CHECK(signatureAfter(bush, [&] { stage.edit(stage.leaf, [](MaterialAsset& look) { look.alphaCutoff *= 0.5f; }); }));
    }
}

TEST("a shadow is drawn from the frame its caster's own mesh or cut-out's map is up, as it is then, whatever else still waits to go up") {
    Stage stage;
    Lit lit;
    ResourceManager& r = stage.resources;
    const MeshHandle late = r.add(engineShape(EngineShapes::CUBE), "test:late");
    const MeshHandle laid = r.add(engineShape(EngineShapes::SPHERE), "test:laid");
    const MaterialHandle mapped = stage.cut("test:mapped", stripes(r));
    ListedWorld world;
    world.add({late, stage.solid});
    world.add({laid, stage.solid, true});
    world.add({stage.shapes.cube, mapped});
    for (uint32_t o = 0; o < 3; ++o) world.move(o, UNDER_SPOT);
    // The three are queued, then two meshes that nothing draws.
    stage.mirror.sync(RenderView{}, r);
    stage.mirror.endFrame();
    r.add(engineShape(EngineShapes::CUBE), "test:unseen");
    r.add(engineShape(EngineShapes::SPHERE), "test:unseen too");

    GLShadowPlan plan;
    TilesShown tiles;
    lit.build(plan, world.objects, stage.mirror);
    tiles.draw(plan, world.objects, stage.mirror);
    const auto cameUp = [&] {
        return (stage.mirror.isComing(late) ? 0 : 1) + (stage.mirror.isComing(laid) ? 0 : 1)
            + (stage.mirror.isComing(mapped) ? 0 : 1);
    };
    int up       = cameUp();
    int followed = 0;  // of the three, those whose tile was drawn again in the frame they came up
    bool right = true;
    bool waits = true;
    constexpr int MOST = 100;
    for (int frame = 0; waits && frame < MOST; ++frame) {
        raisePiece(stage);
        world.next();
        waits = stage.mirror.deferred() > 0;

        const uint64_t before = spotOf(plan).signature;
        lit.build(plan, world.objects, stage.mirror);
        GLShadowPlan fresh;
        lit.build(fresh, world.objects, stage.mirror);
        right = right && tiles.draw(plan, world.objects, stage.mirror) && same(plan, fresh);
        const int now = cameUp();
        if (now != up && waits && spotOf(plan).signature != before) ++followed;
        up = now;
    }
    CHECK(right);
    CHECK(up == 3);
    CHECK(followed == 3);
}

TEST("a cut-out's tile is drawn again in the frame its map goes up, as it casts a solid shadow until then, and again as the map is painted otherwise") {
    Stage stage;
    Lit lit;
    const TextureHandle map     = stripes(stage.resources);
    const MaterialHandle mapped = stage.cut("test:mapped", map);
    ListedWorld world;
    world.add({stage.shapes.cube, mapped});
    world.move(0, UNDER_SPOT);

    // The material goes up before its map.
    constexpr int MOST = 100;
    for (int frame = 0; !stage.mirror.getMaterial(mapped) && frame < MOST; ++frame) raisePiece(stage);
    REQUIRE(stage.mirror.getMaterial(mapped) != nullptr);
    REQUIRE(stage.mirror.isComing(mapped));
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const uint64_t solid = spotOf(plan).signature;

    raise(stage.mirror, stage.resources);
    REQUIRE(!stage.mirror.isComing(mapped));
    world.next();
    lit.build(plan, world.objects, stage.mirror);
    const uint64_t cut = spotOf(plan).signature;
    CHECK(cut != solid);

    stage.edit(map, [](TextureAsset& painted) { painted.pixelData.assign(painted.pixelData.size(), 255); });
    world.next();
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).signature != cut);
}

TEST("a fixed caster that draws another level of detail has its tile drawn again, though other casters of the tile draw both levels before and after") {
    Stage stage;
    Lit lit;
    ListedWorld world(3, {stage.shapes.cube, stage.solid, true});
    for (uint32_t o = 0; o < 3; ++o) world.move(o, UNDER_SPOT + glm::vec3(static_cast<float>(o), 0.0f, 0.0f));
    world.drawLevel(1, stage.shapes.sphere);
    world.drawLevel(2, stage.shapes.sphere);
    world.next({1, 2});
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const uint64_t before = spotOf(plan).signature;
    REQUIRE(spotOf(plan).runs.size() == 2u);

    world.drawLevel(1, stage.shapes.cube);
    world.next({1});
    lit.build(plan, world.objects, stage.mirror);
    REQUIRE(spotOf(plan).runs.size() == 2u);
    CHECK(spotOf(plan).signature != before);
}

TEST("a fixed object changed under a light has the light's tile drawn again, and one changed where the light does not reach leaves it") {
    Stage stage;
    Lit lit;
    ListedWorld world(3, {stage.shapes.cube, stage.solid, true});
    const uint32_t under = 0;
    const uint32_t away  = 1;
    const uint32_t mover = 2;
    world.set(mover, {stage.shapes.cube, stage.solid});
    world.move(under, UNDER_SPOT);
    world.move(away, {60.0f, 0.0f, 0.0f});
    world.move(mover, UNDER_SPOT + glm::vec3(1.0f, 0.0f, 0.0f));
    world.next({under, away, mover});
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    uint64_t before = spotOf(plan).signature;
    REQUIRE(spotOf(plan).order.size() == 2u);

    world.move(away, {60.0f, 0.0f, 5.0f});
    world.next({away});
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).signature == before);

    // Only its place changes.
    world.move(under, UNDER_SPOT + glm::vec3(0.0f, 0.0f, 1.0f));
    world.next({under});
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).signature != before);
    before = spotOf(plan).signature;

    // Gone: the mover alone is left.
    world.set(under, {stage.shapes.cube, stage.solid, true, false});
    world.next({under});
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).order == std::vector<uint32_t>{mover});
    CHECK(spotOf(plan).signature != before);
}

TEST("a tile that holds a caster the frame poses is drawn in every frame, and one of a skinned mesh that nothing poses is kept") {
    Stage stage;
    Lit lit;
    ListedWorld world(2, {stage.walker, stage.solid});
    world.move(0, UNDER_SPOT);
    world.move(1, UNDER_SPOT);
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).signature != 0u);
    REQUIRE(spotOf(plan).runs.size() == 1u);
    CHECK(!spotOf(plan).runs[0].posed);

    world.objects.draws[1].skinCount = 1;
    world.next({1});
    lit.build(plan, world.objects, stage.mirror);
    CHECK(spotOf(plan).signature == 0u);
    REQUIRE(spotOf(plan).runs.size() == 2u);
    CHECK(spotOf(plan).runs[1].posed);
}

TEST("a tile's casters lie in runs of one mesh, the solid ones first and the static before the posed, then those each material cuts side by side") {
    Stage stage;
    Lit lit;
    ListedWorld world;
    // Listed so that no two that share a run follow one another.
    for (int round = 0; round < 2; ++round) {
        world.add({stage.shapes.sphere, stage.frond});
        world.add({stage.walker, stage.solid});
        world.add({stage.shapes.cube, stage.leaf});
        world.add({stage.shapes.sphere, stage.solid, round == 0});
        world.add({stage.shapes.cube, stage.frond});
        world.add({stage.shapes.cube, stage.solid});
    }
    for (uint32_t o = 0; o < 12; ++o) world.move(o, UNDER_SPOT);
    world.objects.draws[1].skinCount = 1;
    world.objects.draws[7].skinCount = 1;
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const ShadowCasterBatch& batch = spotOf(plan);
    REQUIRE(batch.order.size() == 12u);
    REQUIRE(batch.runs.size() == 6u);

    const auto drawOf = [&](size_t run) -> const ObjectDraw& {
        return world.objects.draws[batch.order[batch.runs[run].first]];
    };
    bool alike    = true;  // whether each run is two casters of one mesh and material, the runs end to end
    uint32_t next = 0;
    for (const ShadowRun& run : batch.runs) {
        alike = alike && run.first == next && run.count == 2u;
        next += run.count;
        const ObjectDraw& a = world.objects.draws[batch.order[run.first]];
        const ObjectDraw& b = world.objects.draws[batch.order[run.first + 1]];
        alike = alike && a.mesh == b.mesh && a.material == b.material;
    }
    CHECK(alike);
    for (size_t run = 0; run < 3; ++run) CHECK(drawOf(run).material == stage.solid);
    CHECK(!batch.runs[0].posed);
    CHECK(!batch.runs[1].posed);
    CHECK(batch.runs[2].posed);
    CHECK(drawOf(2).mesh == stage.walker);
    // The ids decide which material comes first; a material's runs stay together.
    CHECK(drawOf(3).material != stage.solid);
    uint32_t turns = 0;
    for (size_t run = 4; run < 6; ++run) turns += drawOf(run).material != drawOf(run - 1).material ? 1 : 0;
    CHECK(turns == 1u);
}

TEST("a tile whose size changed under a still light is culled again for its new size") {
    Stage stage;
    Lit lit;
    ListedWorld world(1, {stage.shapes.cube, stage.solid, true});
    // Its box spans just over the fewest texels a caster is drawn at in the larger tile, and under them in the smaller.
    world.move(0, UNDER_SPOT, 0.17f);
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror, 512);
    REQUIRE(spotOf(plan).culledEdge == 512u);
    REQUIRE(spotOf(plan).order.size() == 1u);

    world.next();
    lit.build(plan, world.objects, stage.mirror, 256);
    REQUIRE(spotOf(plan).culledEdge == 256u);
    CHECK(spotOf(plan).order.empty());
}

TEST("a caster gone from the end, which no list names, casts no more from the next frame on, a viewmodel's like the scene's") {
    Stage stage;
    for (const bool viewmodel : {false, true}) {
        Lit lit;
        ListedWorld world(2, {stage.shapes.cube, stage.solid, false, true, viewmodel});
        world.move(0, UNDER_SPOT);
        world.move(1, UNDER_SPOT);
        GLShadowPlan plan;
        lit.build(plan, world.objects, stage.mirror);
        // A viewmodel's tile is the last.
        const ShadowCasterBatch& tile = plan.batch2D(plan.jobs2D().size() - 1);
        REQUIRE(tile.order.size() == 2u);
        world.removeLast();
        world.next();
        lit.build(plan, world.objects, stage.mirror);
        CHECK(plan.batch2D(plan.jobs2D().size() - 1).order == std::vector<uint32_t>{0});
    }
}

TEST("under the sun a viewmodel has a tile of its own, for its casters of any size, which are in no other tile, and for what moves between it and the sun, and with no sun or none of those there is none") {
    Stage stage;
    Lit lit;
    const glm::vec3 inHand(0.2f, 5.8f, 13.6f);
    const glm::vec3 toSun = -lit.lights().front().direction;
    const Listed fixed{stage.shapes.cube, stage.solid, true};
    const Listed moving{stage.shapes.cube, stage.solid};
    const Listed held{stage.shapes.cube, stage.solid, false, true, true};
    ListedWorld world;
    const uint32_t wall = world.add(fixed);
    const uint32_t door = world.add(moving);
    const uint32_t mat  = world.add(moving);
    const uint32_t grip = world.add(held);
    const uint32_t ball = world.add(held);
    world.move(wall, inHand + 3.0f * toSun, 0.5f);
    world.move(door, inHand + 3.0f * toSun, 0.5f);
    world.move(mat, inHand - 3.0f * toSun, 0.5f);
    world.move(grip, inHand, 0.2f);
    // It spans three texels, too few for a caster in any other tile.
    world.move(ball, inHand, 0.002f);
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);

    const size_t last = plan.jobs2D().size() - 1;
    REQUIRE(plan.jobs2D()[last].casters == TileCasters::Viewmodel);
    CHECK(plan.batch2D(last).order == std::vector<uint32_t>({grip, ball, door}));
    const auto holdsHeld = [&](const ShadowCasterBatch& batch) {
        return std::any_of(batch.order.begin(), batch.order.end(), [&](uint32_t o) {
            return world.objects.draws[o].viewmodel;
        });
    };
    for (size_t j = 0; j < last; ++j) CHECK(!holdsHeld(plan.batch2D(j)));
    for (uint32_t face = 0; face < 6; ++face) CHECK(!holdsHeld(plan.batchCube(0, face)));

    const auto hasOne = [&] {
        lit.build(plan, world.objects, stage.mirror);
        return plan.jobs2D().back().casters == TileCasters::Viewmodel;
    };
    const LightData sun = lit.lights().front();
    lit.lights().erase(lit.lights().begin());
    CHECK(!hasOne());
    lit.lights().insert(lit.lights().begin(), sun);
    CHECK(hasOne());
    const Listed shadowless{stage.shapes.cube, stage.solid, false, false, true};
    for (const uint32_t o : {grip, ball}) world.set(o, shadowless);
    world.next({grip, ball});
    CHECK(hasOne());
    for (const uint32_t o : {door, mat}) world.set(o, fixed);
    world.next({door, mat});
    CHECK(!hasOne());
}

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

TEST("two casters that trade the signs of a number each draw their tile again") {
    Stage stage;
    Lit lit;
    ListedWorld world(2, {stage.shapes.cube, stage.solid});
    // Each matrix's y is the upper half of a hashed 64-bit word, so its sign is the word's top bit.
    world.move(0, glm::vec3(-4.0f, 1.0f, 0.0f));
    world.move(1, glm::vec3(-3.0f, -1.0f, 0.0f));
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const size_t spot     = plan.jobs2D().size() - 1;
    const uint64_t before = plan.batch2D(spot).signature;
    REQUIRE(plan.batch2D(spot).order.size() == 2u);

    world.move(0, glm::vec3(-4.0f, -1.0f, 0.0f));
    world.move(1, glm::vec3(-3.0f, 1.0f, 0.0f));
    world.next({}, {0, 1});
    lit.build(plan, world.objects, stage.mirror);
    REQUIRE(plan.batch2D(spot).order.size() == 2u);
    CHECK(plan.batch2D(spot).signature != before);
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
