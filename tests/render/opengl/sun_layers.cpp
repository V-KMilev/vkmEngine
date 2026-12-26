// The sun's layers (GLSunLayerCache) keep the fixed casters' shadows, and one more keeps what the rain falls on: each shows what a whole draw would, and a frame draws only what changed.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_access.hpp>

#include "vkm_opengl/core/gl.h"

#include "base/math/aabb.h"
#include "frame/light/gl_shadow_plan.h"
#include "io/asset/engine_assets.h"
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

TEST("the sun's layers show each fixed caster as the eye walks among them, a small part drawn a step, and as one rises out of their depth") {
    const Stage stage;
    ListedWorld world = field(stage);
    Walk walk(stage, world);
    glm::vec3 eye(0.0f, 2.0f, 4.0f);
    walk.lit.standAt(eye);
    REQUIRE(walk.draw());
    REQUIRE(drawn(walk.plan) == NUM_CASCADES * LAYER_TEXELS);

    constexpr int STEPS = 20;  // each way
    bool right = true;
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

    walk.lit.standAt({0.0f, 1.0f, 2.0f});
    world.next();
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

TEST("the map of what the rain falls on shows each fixed thing but a plant, in still air too, as the eye walks, and what moved while it was dry is there when it rains again") {
    const Stage stage;
    ListedWorld world = field(stage);
    world.objects.draws[MIDDLE].sway = 0.5f;
    Walk walk(stage, world);
    Rain& rain = walk.lit.weather().rain;
    glm::vec3 eye(0.0f, 2.0f, 4.0f);
    walk.lit.standAt(eye);
    REQUIRE(walk.draw());
    CHECK(!walk.plan.seesOpenSky());

    rain.fall = 1.0f;
    world.next();
    CHECK(walk.draw());
    CHECK(walk.plan.seesOpenSky());
    CHECK(layersOf(walk.plan) == std::set<uint32_t>{OPEN_SKY_LAYER});
    CHECK(castersOf(walk.plan).count(MIDDLE) == 0u);
    CHECK(castersOf(walk.plan).count(MIDDLE + 1) == 1u);
    bool right = true;
    for (int i = 0; i < 40; ++i) {
        eye.x += 1.0f;
        walk.lit.standAt(eye);
        world.next();
        right = walk.draw() && right;
    }
    CHECK(right);

    rain.fall = 0.0f;
    // To places that LayersShown looks at, whichever way its lattice runs.
    const std::vector<uint32_t> moved = {MIDDLE - 3 * ROW - 3, MIDDLE - 3 * ROW + 3, MIDDLE + 3 * ROW - 3, MIDDLE + 3 * ROW + 3};
    for (const uint32_t o : moved) world.move(o, world.objects.bounds[o].center() * (9.6f / 9.0f), 0.4f);
    world.next(moved);
    CHECK(walk.draw());
    rain.fall = 1.0f;
    world.next();
    CHECK(walk.draw());
}

TEST("where nothing is fixed, the map of what the rain falls on is emptied once, and then only what moves is drawn over it") {
    const Stage stage;
    ListedWorld world(2, {stage.shapes.cube, stage.solid, false});
    world.move(0, {0.0f, 0.0f, 0.0f}, 0.4f);
    world.move(1, {3.0f, 0.0f, 0.0f}, 0.4f);
    Lit lit;
    lit.weather().now.rain = 1.0f;
    lit.standAt({0.0f, 2.0f, 4.0f});
    GLShadowPlan plan;
    const auto emptied = [&] {
        world.next();
        lit.build(plan, world.objects, stage.mirror);
        const std::vector<SunLayerJob>& jobs = plan.layerJobs();
        CHECK(plan.seesOpenSky());
        CHECK(std::any_of(jobs.begin(), jobs.end(), [](const SunLayerJob& job) { return job.movers; }));
        return std::any_of(jobs.begin(), jobs.end(), [](const SunLayerJob& job) { return !job.movers; });
    };
    CHECK(emptied());
    CHECK(!emptied());
    CHECK(!emptied());
}

TEST("under a closed cover the sun draws no tile of what moves, while its layers are kept for when the sky opens") {
    const Stage stage;
    ListedWorld world = field(stage);
    Lit lit;
    GLShadowPlan plan;
    lit.build(plan, world.objects, stage.mirror);
    const size_t clear = plan.jobs2D().size();

    lit.weather().clouds.cover = 1.0f;
    lit.standAt({40.0f, 6.0f, 14.0f});
    world.next();
    lit.build(plan, world.objects, stage.mirror);
    CHECK(plan.jobs2D().size() == clear - NUM_CASCADES);
    CHECK(!plan.layerJobs().empty());

    lit.weather().clouds.cover = 0.9f;
    world.next();
    lit.build(plan, world.objects, stage.mirror);
    CHECK(plan.jobs2D().size() == clear);
    CHECK(plan.layerJobs().empty());
}

TEST("a fixed caster whose mesh is replaced by a smaller one, as ground dug away out of view, casts as its old copy until the new one is up or it is given another level of detail, and from that frame none of the sun's layers shows the old one") {
    Stage stage;
    const auto shaped = [&](const glm::vec3& size) {
        MeshAsset made = engineShape(EngineShapes::CUBE);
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

    bool right     = true;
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

TEST("a wind that rises takes the casters that sway out of the sun's layers, blowing on it draws nothing there, and once it dies they are back") {
    const Stage stage;
    ListedWorld world = field(stage);
    const std::vector<uint32_t> plants = {MIDDLE, MIDDLE + 1};
    for (const uint32_t plant : plants) world.objects.draws[plant].sway = 0.5f;
    Walk walk(stage, world);
    walk.lit.standAt({0.0f, 2.0f, 4.0f});
    REQUIRE(walk.draw());
    REQUIRE(castersOf(walk.plan).count(MIDDLE) == 1u);

    world.objects.windy   = true;
    world.objects.swaying = plants;
    world.next();
    CHECK(walk.draw());
    CHECK(drawn(walk.plan) > 0u);
    CHECK(drawn(walk.plan) < LAYER_TEXELS / 2);
    world.next();
    CHECK(walk.draw());
    CHECK(drawn(walk.plan) == 0u);

    world.objects.windy = false;
    world.objects.swaying.clear();
    world.next();
    CHECK(walk.draw());
    CHECK(castersOf(walk.plan).count(MIDDLE) == 1u);
}
