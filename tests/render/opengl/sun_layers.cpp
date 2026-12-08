// The sun's layers (GLSunLayerCache) keep the fixed casters' shadows: each shows what a whole draw would, and a frame draws only what changed.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_access.hpp>

#include "vkm_opengl/core/gl.h"

#include "base/math/aabb.h"
#include "ecs/component/render/lod.h"
#include "engine_defaults.h"
#include "frame/light/gl_shadow_plan.h"
#include "storage/light/gl_shadow_atlas.h"

#include "harness/check.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/shadow_plans.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t LAYER_EDGE   = GLShadowAtlas::sunLayerResolution(Lit::TILE_RES);
constexpr uint32_t LAYER_TEXELS = LAYER_EDGE * LAYER_EDGE;

constexpr uint32_t ROW = 16;

ListedWorld field(const Stage& stage) {
    ListedWorld world(ROW * ROW, {stage.shapes.cube, stage.solid, true});
    for (uint32_t o = 0; o < ROW * ROW; ++o) {
        const glm::vec2 cell = glm::vec2(o % ROW, o / ROW) - static_cast<float>(ROW / 2);
        world.move(o, {3.0f * cell.x, 0.0f, 3.0f * cell.y}, 0.4f);
    }
    world.next();
    return world;
}

constexpr uint32_t MIDDLE = ROW * ROW / 2 + ROW / 2;

uint32_t drawn(const GLShadowPlan& plan) {
    uint32_t texels = 0;
    for (const SunLayerJob& job : plan.layerJobs()) {
        if (job.stale.empty()) texels += job.rect.width * job.rect.height;
        for (const SunLayerRect& stale : job.stale) texels += stale.width * stale.height;
    }
    return texels;
}

std::set<uint32_t> castersOf(const GLShadowPlan& plan) {
    std::set<uint32_t> casters;
    for (size_t j = 0; j < plan.layerJobs().size(); ++j) {
        const std::vector<uint32_t>& order = plan.layerBatch(j).order;
        casters.insert(order.begin(), order.end());
    }
    return casters;
}

std::map<uint32_t, std::pair<MeshHandle, float>> levelsOf(const GLShadowPlan& plan, uint32_t o) {
    std::map<uint32_t, std::pair<MeshHandle, float>> drawn;
    for (size_t j = 0; j < plan.layerJobs().size(); ++j) {
        const ShadowCasterBatch& batch = plan.layerBatch(j);
        for (const ShadowRun& run : batch.runs) {
            const auto first = batch.order.begin() + run.first;
            if (std::find(first, first + run.count, o) == first + run.count) continue;
            drawn[plan.layerJobs()[j].layer] = {run.mesh, plan.layerJobs()[j].levelsAt};
        }
    }
    return drawn;
}

// In meters.
float texelOf(const SunLayerJob& job) {
    return 2.0f / (static_cast<float>(job.rect.width) * glm::length(glm::vec3(glm::row(job.lightVP, 0))));
}

std::set<uint32_t> layersOf(const GLShadowPlan& plan) {
    std::set<uint32_t> layers;
    for (const SunLayerJob& job : plan.layerJobs()) layers.insert(job.layer);
    return layers;
}

struct Walk {
    const Stage& stage;
    ListedWorld& world;
    Lit          lit;
    GLShadowPlan plan;
    LayersShown  shown;

    Walk(const Stage& on, ListedWorld& of) : stage(on), world(of) {}

    bool draw() {
        lit.build(plan, world.objects, stage.mirror);
        shown.draw(plan, world.objects, stage.mirror);
        GLShadowPlan fresh;
        lit.build(fresh, world.objects, stage.mirror);
        return shown.showsAsDrawnNow(fresh, world.objects, stage.mirror);
    }
};

} // namespace

TEST("as the eye walks among fixed casters, along each side of the sun's layers, back and aslant, every layer shows what it would drawn whole, and no step draws half of one") {
    const Stage stage;
    ListedWorld world = field(stage);
    Walk walk(stage, world);
    glm::vec3 eye(0.0f, 2.0f, 4.0f);
    walk.lit.standAt(eye);
    REQUIRE(walk.draw());
    REQUIRE(drawn(walk.plan) == NUM_CASCADES * LAYER_TEXELS);

    constexpr int STEPS = 20;  // each way
    bool right    = true;
    uint32_t most = 0;  // texels in a frame
    uint32_t all  = 0;
    for (const glm::vec3& step : {
        glm::vec3(0.3f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, 0.3f),
        glm::vec3(-0.3f, 0.0f, 0.0f),
        glm::vec3(0.0f, 0.0f, -0.3f),
        glm::vec3(0.2f, 0.1f, 0.2f),
        glm::vec3(-0.2f, -0.1f, -0.2f),
        glm::vec3(0.2f, 0.0f, -0.2f),
    }) {
        for (int i = 0; i < STEPS; ++i) {
            eye += step;
            walk.lit.standAt(eye);
            world.next();
            right = walk.draw() && right;
            most  = std::max(most, drawn(walk.plan));
            all  += drawn(walk.plan);
        }
    }
    CHECK(right);
    CHECK(all > 0u);
    CHECK(most < LAYER_TEXELS / 2);
}

TEST("a fixed caster given other levels of detail, moved, gone or come is drawn again in the steps of the window where it stood and stands, in every layer of the sun in that frame, and no caster further off is") {
    const Stage stage;
    ListedWorld world = field(stage);
    const Listed crate{stage.shapes.cube, stage.solid, true};
    // One more at the end, so that it can be removed, in the place of one moved out of the field.
    const uint32_t last = world.add(crate);
    world.move(MIDDLE + ROW, {0.0f, 0.0f, -30.0f}, 0.4f);
    world.move(last, {0.0f, 0.0f, 3.0f}, 0.4f);
    world.next({MIDDLE + ROW, last});
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());

    const auto redraws = [&](uint32_t changed, std::set<uint32_t> casters) {
        world.next(changed < world.objects.draws.size() ? std::vector<uint32_t>{changed} : std::vector<uint32_t>{});
        CHECK(walk.draw());
        CHECK(layersOf(walk.plan).size() == NUM_CASCADES);
        CHECK(drawn(walk.plan) < LAYER_TEXELS / 4);
        CHECK(castersOf(walk.plan) == casters);
        world.next();
        walk.draw();
        CHECK(walk.plan.layerJobs().empty());
    };
    world.giveLevels(MIDDLE, {{stage.shapes.sphere, 0.0f}});
    redraws(MIDDLE, {MIDDLE});
    // The same level from further than any layer's texel picks it.
    world.giveLevels(MIDDLE, {{stage.shapes.sphere, 1000.0f}});
    redraws(MIDDLE, {MIDDLE});
    world.move(MIDDLE, {0.0f, 0.0f, 0.5f}, 0.4f);
    redraws(MIDDLE, {MIDDLE});
    world.set(MIDDLE, {stage.shapes.cube, stage.solid, true, false});
    redraws(MIDDLE, {});
    world.set(MIDDLE, crate);
    redraws(MIDDLE, {MIDDLE});
    world.removeLast();
    redraws(last, {});
    CHECK(world.add(crate) == last);
    world.move(last, {0.0f, 0.0f, 3.0f}, 0.4f);
    redraws(last, {last});
}

TEST("a fixed caster that stands out of the depth the sun's layers span has every layer drawn whole, deep enough for it") {
    const Stage stage;
    ListedWorld world = field(stage);
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());
    world.move(MIDDLE, {0.0f, 30.0f, 0.0f}, 0.4f);
    world.next({MIDDLE});
    CHECK(walk.draw());
    CHECK(drawn(walk.plan) == NUM_CASCADES * LAYER_TEXELS);
    const glm::mat4& whole = walk.plan.layerJobs().front().lightVP;
    const Math::AABB seen  = Math::transform(whole, world.objects.bounds[MIDDLE]);
    CHECK(seen.min.z > -1.0f);
    CHECK(seen.max.z < 1.0f);
}

TEST("frames that plan no shadow, as those behind the loading screen, cost the sun's layers nothing where nothing fixed changed in them, and what changed in one of them is drawn in its place") {
    const Stage stage;
    ListedWorld world = field(stage);
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());

    for (int frame = 0; frame < 5; ++frame) world.next();
    CHECK(walk.draw());
    CHECK(walk.plan.layerJobs().empty());

    world.giveLevels(MIDDLE, {{stage.shapes.sphere, 0.0f}});
    world.next({MIDDLE});
    world.move(MIDDLE + 1, {3.0f, 0.0f, 0.5f}, 0.4f);
    world.next({MIDDLE + 1});
    for (int frame = 0; frame < 5; ++frame) world.next();
    CHECK(walk.draw());
    CHECK(castersOf(walk.plan) == (std::set<uint32_t>{MIDDLE, MIDDLE + 1}));
}

TEST("fixed casters changed in a frame have each layer they cover drawn whole, and the others only where they stand") {
    const Stage stage;
    ListedWorld world = field(stage);
    // As wide as the gap to the next, so that they cover the ground.
    std::vector<uint32_t> all(ROW * ROW);
    std::iota(all.begin(), all.end(), 0u);
    for (const uint32_t o : all) world.move(o, glm::vec3(world.objects.models[o][3]), 1.5f);
    world.next(all);
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());

    for (const uint32_t o : all) world.giveLevels(o, {{stage.shapes.sphere, 0.0f}});
    world.next(all);
    CHECK(walk.draw());
    std::set<uint32_t> whole;
    std::set<uint32_t> placed;
    for (const SunLayerJob& job : walk.plan.layerJobs()) (job.stale.empty() ? whole : placed).insert(job.layer);
    CHECK(!whole.empty());
    CHECK(!placed.empty());
    CHECK(drawn(walk.plan) < NUM_CASCADES * LAYER_TEXELS);
}

TEST("fixed casters whose meshes go up one after another, one in each frame, are each in every layer of the sun in that frame, which draws only where they stand") {
    Stage stage;
    // Apart, then as wide as the gap to the next, so that their places overlap.
    for (const float half : {0.4f, 1.5f}) {
        ListedWorld world = field(stage);
        std::vector<MeshHandle> late;
        std::vector<uint32_t>   casters;
        for (uint32_t i = 0; i < 12; ++i) {
            const std::string name = "test:late" + std::to_string(i) + (half > 1.0f ? ":wide" : "");
            late.push_back(stage.resources.add(engineShape(EngineDefaults::Shapes::SPHERE), name));
            // In rows of four about the middle.
            casters.push_back(MIDDLE + i % 4 + i / 4 * ROW);
            world.set(casters.back(), {late.back(), stage.solid, true});
            world.move(casters.back(), glm::vec3(world.objects.models[casters.back()][3]), half);
        }
        world.next(casters);
        Walk walk(stage, world);
        walk.lit.standAt({0.0f, 1.0f, 2.0f});
        REQUIRE(walk.draw());

        for (const MeshHandle& mesh : late) {
            world.next();
            stage.mirror.ensureDrawn(mesh, {}, stage.resources);
            CHECK(walk.draw());
            // The widest one holds them all.
            CHECK(layersOf(walk.plan).count(NUM_CASCADES - 1) == 1u);
            if (half < 1.0f) CHECK(drawn(walk.plan) < LAYER_TEXELS / 4);
        }
    }
}

TEST("a fixed caster whose mesh goes up again, or whose material cuts it otherwise, is in every layer of the sun in that frame, drawn only where it stands, and a change of its color alone draws nothing") {
    Stage stage;
    ListedWorld world = field(stage);
    world.set(MIDDLE, {stage.shapes.sphere, stage.leaf, true});
    world.next({MIDDLE});
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());

    const auto followed = [&] {
        world.next();
        return walk.draw() && castersOf(walk.plan) == std::set<uint32_t>{MIDDLE};
    };
    stage.upload(stage.shapes.sphere);
    CHECK(followed());
    stage.edit(stage.leaf, [](MaterialAsset& look) { look.alphaCutoff *= 0.5f; });
    CHECK(followed());

    world.next();
    stage.edit(stage.leaf, [](MaterialAsset& look) { look.albedo.r *= 0.5f; });
    CHECK(walk.draw());
    CHECK(walk.plan.layerJobs().empty());
}

TEST("a fixed caster whose mesh is replaced by a smaller one, as ground dug away out of view, casts as its old copy until the new one is up or it is given another level of detail, and from that frame none of the sun's layers shows the old one") {
    Stage stage;
    const auto shaped = [&](const glm::vec3& size) {
        MeshAsset made = engineShape(EngineDefaults::Shapes::CUBE);
        for (auto& vertex : made.vertices) vertex.position = (vertex.position + 0.5f) * size;
        made.computeAndSetBounds();
        return made;
    };
    for (const bool switches : {false, true}) {
        const MeshHandle ground = stage.resources.add(
            shaped({8.0f, 5.0f, 8.0f}),
            switches ? "test:ground" : "test:hill"
        );
        raise(stage.mirror, stage.resources);
        ListedWorld world = field(stage);
        const auto stand = [&](const glm::vec3& at) {
            world.set(MIDDLE, {ground, stage.solid, true});
            world.move(MIDDLE, at, 0.5f);
            const Math::AABB& box = stage.resources.get(ground).bounds;
            world.objects.bounds[MIDDLE] = {box.min + at, box.max + at};
            world.next({MIDDLE});
        };
        // Stood elsewhere first, drawn from the same copy.
        stand({-12.0f, 0.0f, -12.0f});
        Walk walk(stage, world);
        walk.lit.standAt({0.0f, 1.0f, 2.0f});
        REQUIRE(walk.draw());
        stand(glm::vec3(0.0f));
        REQUIRE(walk.draw());

        // Its box is the new mesh's from this frame on.
        stage.resources.edit(ground) = shaped({1.0f, 0.5f, 1.0f});
        stage.resources.commit(ground);
        stand(glm::vec3(0.0f));
        CHECK(walk.draw());
        world.next();
        CHECK(walk.draw());
        CHECK(walk.plan.layerJobs().empty());

        if (switches) world.giveLevels(MIDDLE, {{stage.shapes.cube, 0.0f}});
        else raise(stage.mirror, stage.resources);
        world.next({MIDDLE});
        CHECK(walk.draw());
        CHECK(layersOf(walk.plan).size() == NUM_CASCADES);
    }
}

TEST("as the eye walks past fixed casters whose levels it picks anew, no place of the sun's layers is stale, and each layer still shows what it would drawn whole") {
    const Stage stage;
    ListedWorld world = field(stage);
    for (uint32_t o = 0; o < ROW * ROW; ++o) world.giveLevels(o, {{stage.shapes.sphere, 3.0f}});
    Walk walk(stage, world);
    glm::vec3 eye(-12.0f, 1.0f, 0.5f);
    // Draws each object at the level the eye picks from its distance, as the cull does, and remakes those that changed.
    uint32_t picked = 0;
    const auto look = [&] {
        std::vector<uint32_t> remade;
        for (uint32_t o = 0; o < ROW * ROW; ++o) {
            const MeshHandle& level = world.objects.meshAt(o, glm::distance(eye, world.objects.bounds[o].center()));
            if (level == world.objects.draws[o].mesh) continue;
            world.drawLevel(o, level);
            remade.push_back(o);
        }
        picked += static_cast<uint32_t>(remade.size());
        world.next(remade);
    };
    look();
    walk.lit.standAt(eye);
    REQUIRE(walk.draw());
    picked = 0;

    bool right    = true;
    uint32_t stale = 0;
    for (int step = 0; step < 80; ++step) {
        eye.x += 0.3f;
        walk.lit.standAt(eye);
        look();
        right = walk.draw() && right;
        for (const SunLayerJob& job : walk.plan.layerJobs()) stale += job.stale.empty() ? 0u : 1u;
    }
    REQUIRE(picked > ROW);
    CHECK(right);
    CHECK(stale == 0u);
}

TEST("each sun layer draws a fixed caster at the level its texel picks, as the eye would from where one of the pixels its levels are made for spans that texel, and a new texel picks again") {
    Stage stage;
    const MeshHandle post = stage.resources.add(engineShape(EngineDefaults::Shapes::CYLINDER), "test:post");
    raise(stage.mirror, stage.resources);
    ListedWorld world = field(stage);
    world.giveLevels(MIDDLE, {{stage.shapes.sphere, 8.0f}, {post, 20.0f}});
    world.next({MIDDLE});
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    REQUIRE(walk.draw());

    // Checks that each layer draws it with what its texel picks. Answers the meshes the layers picked.
    const auto picks = [&](const std::map<uint32_t, std::pair<MeshHandle, float>>& drawn) {
        std::set<uint32_t> meshes;
        for (const auto& [layer, level] : drawn) {
            CHECK(level.first == world.objects.meshAt(MIDDLE, level.second));
            meshes.insert(level.first.id());
        }
        return meshes;
    };
    const std::map<uint32_t, std::pair<MeshHandle, float>> first = levelsOf(walk.plan, MIDDLE);
    REQUIRE(first.size() == NUM_CASCADES);
    CHECK(picks(first).size() == 3u);
    for (const SunLayerJob& job : walk.plan.layerJobs()) CHECK_NEAR(job.levelsAt / LOD::distanceSpanning(texelOf(job)), 1.0f, 1e-3f);

    // A shorter reach: finer texels, each layer drawn at them on its turn.
    walk.lit.reachTo(10.0f);
    std::map<uint32_t, std::pair<MeshHandle, float>> then;
    for (uint32_t frame = 0; frame < NUM_CASCADES; ++frame) {
        world.next();
        walk.draw();
        for (const auto& [layer, level] : levelsOf(walk.plan, MIDDLE)) then[layer] = level;
    }
    REQUIRE(then.size() == NUM_CASCADES);
    picks(then);
    uint32_t repicked = 0;
    for (const auto& [layer, level] : then) repicked += level.first == first.at(layer).first ? 0u : 1u;
    CHECK(repicked > 0u);
    world.next();
    CHECK(walk.draw());
}

TEST("a stale place of a sun layer is cleared, and what is drawn into the layer then lands in the box around its stale places alone") {
    const Gpu gpu;
    GLShadowAtlas atlas;
    atlas.init(2048);
    const uint32_t edge = atlas.sunLayerResolution();
    constexpr uint32_t LAYER = 1;
    const glm::vec4 uv = GLShadowAtlas::sunLayerUV(LAYER);
    const glm::ivec2 corner = glm::ivec2(glm::vec2(uv) / uv.z * static_cast<float>(edge) + 0.5f);

    atlas.beginSunLayer(LAYER, {0, 0, edge, edge}, {});
    CHECK(glIsEnabled(GL_SCISSOR_TEST) == GL_FALSE);
    atlas.beginSunLayer(LAYER, {edge / 2, 0, edge / 2, edge}, {{edge / 2 + 8, 16, 8, 4}, {edge / 2 + 40, 20, 16, 4}});
    GLint box[4] = {};
    glGetIntegerv(GL_SCISSOR_BOX, box);
    CHECK(glIsEnabled(GL_SCISSOR_TEST) == GL_TRUE);
    CHECK(box[0] == corner.x + static_cast<GLint>(edge / 2 + 8));
    CHECK(box[1] == corner.y + 16);
    CHECK(box[2] == 48);
    CHECK(box[3] == 8);
    glDisable(GL_SCISSOR_TEST);
}
