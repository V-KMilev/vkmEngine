// How a world that arrives goes up and is drawn behind the loading screen, which covers it until it is ready to show.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/frame/arrival/scene_change.h"
#include "gl_backend.h"
#include "core/frame/arrival/arrival_stages.h"
#include "frame/gl_warming.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "system/loading/loading_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "render/opengl/arrival.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// Hidden objects are warmed all the same.
void crowdedYard(Scene& scene, ResourceManager& r, uint32_t count, bool looks) {
    yard(scene, r);
    const Shapes shapes(r);
    const MaterialHandle crowd = looks ? MaterialHandle{} : material(r, "test:crowd", glm::vec3(0.5f));
    constexpr uint32_t ACROSS  = 64;
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec3 at(static_cast<float>(i % ACROSS) - 32.0f, -10.0f, -static_cast<float>(i / ACROSS));
        const float shade = static_cast<float>(i) / static_cast<float>(count);
        const MaterialHandle look = looks ? material(r, "test:crowd" + std::to_string(i), glm::vec3(shade)) : crowd;
        place(scene, shapes.cube, look, at, glm::vec3(0.5f));
    }
}

constexpr int SLOWED = 2000;  ///< The most frames a test is given to see what it waits for.

} // namespace

TEST("a world that arrives is covered by the loading screen until it is ready, then shown") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    Scene& scene   = screen.scene();
    // The same yard twice, so it shows at last what it showed before.
    Yard room;
    Picture before, arrived;
    FromTheLift lift;
    arrival.play([&] { yard(scene, screen.resources()); }, [&] {
        before = screen.picture();
        room   = yard(scene, screen.resources());
    }, [&](int after) {
        if (after == 1) arrived = screen.picture();
        return lift.look(arrival, after);
    });

    const Rect red = Rect::around(pixelOf(scene, room.eye, {-1.6f, 0.5f, 0.5f}), 4);
    const auto reddish = [&](const Picture& p) { return p.mean(red).x > 2.0f * p.mean(red).z; };
    std::printf("  covered: %.3f of the frame unlike the world\n", differing(arrived, before));
    REQUIRE(!lift.later.rgb.empty());
    CHECK(reddish(before));
    CHECK(!reddish(arrived));
    CHECK(differing(arrived, before) > 0.5f);
    CHECK(lit(arrived) > 0.5f);
    CHECK(reddish(lift.later));
    CHECK(differing(lift.later, before) <= SAME_SHARE);
}

TEST("a frame the loading screen covers ends its shadow cull with it, before the next rewrites what the cull reads") {
    Arriving arrival;
    Screen& screen = arrival.screen;
    // The second world arrives with the workers held and a texture still decoding, so its frame neither warms nor runs a shadow pass to join the caster cull. The harness then rewrites what that frame drew from: a cull still queued would read the rewrite.
    Picture before, arrived;
    FromTheLift lift;
    std::optional<HeldWorkers> held;
    TextureHandle decoding;
    arrival.play([&] { yard(screen.scene(), screen.resources()); }, [&] {
        before = screen.picture();
        held.emplace();
        yard(screen.scene(), screen.resources());
        TextureAsset texture;
        texture.loading = true;
        decoding        = screen.resources().add(std::move(texture), "test:decoding");
    }, [&](int after) {
        if (after == 1) {
            arrived = screen.picture();
            held->release();
            screen.resources().edit(decoding).loading = false;
        }
        return lift.look(arrival, after);
    });

    REQUIRE(!lift.later.rgb.empty());
    CHECK(differing(arrived, before) > 0.5f);
    CHECK(differing(lift.later, before) <= SAME_SHARE);
}

TEST("a world that arrives is drawn whole behind the loading screen before it shows") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    yard(scene, screen.resources());

    // The same yard arrives again: by the frame it first shows as before, the backend must have warmed all of it, so that frame builds no program.
    Picture before;
    int  shownAt = 0;
    bool warmed  = false;
    screen.play(UNDER_WAY + 40, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            before = screen.picture();
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            yard(scene, screen.resources());
        }
        if (after < 1 || shownAt > 0 || differing(screen.picture(), before) >= 0.002f) return;
        shownAt = after;
        warmed  = screen.gl().warming().done() > 0 && screen.gl().warming().left() == 0;
    }, 16);

    REQUIRE(shownAt > 0);
    CHECK(warmed);
}

TEST("a world drawn whole behind the loading screen keeps its sun's layers through the frames the screen still covers") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    plainRoom(screen);

    // The same room arrives again, covered while it bakes. Nothing moves, so its first shown frame draws none of the sun's layers again.
    int coveredWhole = 0;
    bool shown = false;
    uint64_t redrawn = 0;
    constexpr int MOST = 2000;  // frames on, at the most
    screen.play(UNDER_WAY + MOST, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            plainRoom(screen);
        }
        if (after < 1) return;
        if (screen.game().engine().sceneChange().covered()) {
            coveredWhole += reached(screen, ArrivalStages::Stage::Captures) ? 1 : 0;
            return;
        }
        for (const SunLayerJob& job : screen.gl().shadowPlan().layerJobs()) {
            redrawn += static_cast<uint64_t>(job.rect.width) * job.rect.height;
        }
        shown = true;
        screen.finish();
    }, 16);

    REQUIRE(shown);
    std::printf(
        "  %d frames covered once drawn whole; the first shown draws %llu texels of its sun's layers again\n",
        coveredWhole,
        static_cast<unsigned long long>(redrawn)
    );
    CHECK(coveredWhole > 0);
    CHECK(redrawn == 0u);
}

TEST("the renderer's programs are made ready while the viewport has no pixels, as an editor's previews need them too") {
    Screen screen;
    screen.chrome().viewport = {0, 0, 0, 0};
    const int ready = screen.game().runUntil(30000, [&](int) {
        // For the driver to build them.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        // None owed once the renderer has found them ready, as a preview's draw asks.
        return screen.readiness().programs == 0;
    }, 0);
    CHECK(ready > 0);
}

TEST("a world emptied and its asset graph replaced is drawn while the next is still to come, with none of the levels it named") {
    Screen screen;
    Scene& scene = screen.scene();
    {
        // A fixed mesh with a level of detail, its level a mesh of the graph about to go.
        const Shapes shapes(screen.resources());
        const EntityId object = place(
            scene,
            shapes.cube,
            material(screen.resources(), "test:red", {0.9f, 0.05f, 0.05f}),
            {0.0f, 2.0f, 0.0f},
            glm::vec3(4.0f)
        );
        scene.get<Mesh>(object).movable = false;
        LOD lod;
        lod.levels = {{shapes.sphere, 15.0f}};
        scene.add(object, lod);
        addSun(scene);
        addEye(scene, {0.0f, 2.0f, 8.0f}, {0.0f, 2.0f, 0.0f});
    }

    // As an editor opening another project: the world emptied and its asset graph replaced, while the new world loads off the frame.
    int after = 0;
    screen.play(UNDER_WAY + 3, [&](int frame) {
        if (frame == UNDER_WAY) {
            scene.clear();
            ResourceManager replaced;
            screen.resources().swap(replaced);
        }
        if (frame > UNDER_WAY) ++after;
    });
    CHECK(after == 3);
}

TEST("a world's assets go up behind the loading screen over frames, what it owes never growing, and it shows once all are up") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    yard(scene, screen.resources());

    // Another world arrives: the yard, and small textures of a piece each, more than a frame puts up.
    constexpr uint32_t SIDE     = 64;
    constexpr uint32_t TEXTURES = 2000;
    // It only stops a hang: a row goes up every PROGRESS_FRAMES + 1 frames at the least, and a texture's levels hold under twice its rows.
    constexpr int MOST = static_cast<int>(TEXTURES * 2 * SIDE * (FrameWork::PROGRESS_FRAMES + 1));
    const auto white = [](uint32_t, uint32_t) { return glm::vec4(1.0f); };
    std::vector<uint32_t> owed;
    bool coveredWhileOwed = true;
    screen.play(UNDER_WAY + MOST, [&](int frame) {
        const int after = frame - UNDER_WAY;
        if (after == 0) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            yard(scene, screen.resources());
            ResourceManager& r = screen.resources();
            for (uint32_t i = 0; i < TEXTURES; ++i) {
                texture(r, "test:map" + std::to_string(i), SIDE, TextureUsage::Color, white);
            }
        }
        if (after < 1) return;
        const uint32_t left = screen.readiness().uploads;
        owed.push_back(left);
        if (left > 0 && !screen.game().engine().sceneChange().arrival().waiting()) coveredWhileOwed = false;
        if (left == 0) screen.finish();
    }, 16);

    REQUIRE(owed.size() > 2u);
    uint32_t most = 0;
    for (size_t i = 1; i < owed.size(); ++i) {
        CHECK(owed[i] <= owed[i - 1]);
        most = std::max(most, owed[i - 1] - owed[i]);
    }
    // How many a frame takes is what they cost there, said and not checked.
    std::printf("  %u textures: up in %zu frames, %u in one at the most\n", TEXTURES, owed.size(), most);
    CHECK(owed.back() == 0u);
    CHECK(coveredWhileOwed);
}

namespace {

enum class Late { Map, Plant, LayerMap, Further };

// Each late alone, so none is covered by another's wait, in a test of its own: all in one outlast a test's time limit where frames are slow.
void keepsItsScreen(Late late) {
    Arriving arrival;
    Screen& screen     = arrival.screen;
    ResourceManager& r = screen.resources();
    // As the loader names them before their files are decoded: in the graph, with nothing in them.
    const auto decoding = [&](auto asset, const std::string& name) {
        asset.loading = true;
        return r.add(std::move(asset), name);
    };
    const auto color = [] {
        TextureAsset map;
        map.params.internalFormat = inferInternalFormat(4, TextureUsage::Color);
        return map;
    };
    const auto mapped = [&](const std::string& name, TextureHandle map) {
        MaterialAsset look;
        look.albedoTexture = map;
        return r.add(std::move(look), name);
    };
    TextureHandle map, layerMap;
    MeshHandle plant, further;
    const auto decoded = [&](Late which) {
        const auto fill = [&](TextureHandle texture) {
            TextureAsset dot = color();
            dot.params.width  = 1;
            dot.params.height = 1;
            dot.pixelData.assign(4, 255);
            REQUIRE(r.swapValue(texture, dot));
        };
        const auto shape = [&](MeshHandle mesh) {
            MeshAsset cube = engineShape(EngineShapes::CUBE);
            REQUIRE(r.swapValue(mesh, cube));
        };
        if (which == Late::Map) fill(map);
        if (which == Late::Plant) shape(plant);
        if (which == Late::LayerMap) fill(layerMap);
        if (which == Late::Further) shape(further);
    };
    const auto build = [&] {
        Scene& scene = screen.scene();
        yard(scene, r);
        map      = decoding(color(), "test:map");
        layerMap = decoding(color(), "test:layer_map");
        plant    = decoding(MeshAsset{}, "test:plant");
        further  = decoding(MeshAsset{}, LOD::levelName("test:plant", 1));
        place(scene, Shapes(r).cube, mapped("test:mapped", map), {2.0f, 0.5f, 0.0f});

        TerrainAsset land;
        land.resolution = TerrainAsset::MIN_RESOLUTION;
        land.size       = 16.0f;
        land.heights.assign(static_cast<size_t>(land.resolution) * land.resolution, -0.5f);
        land.weights.assign(land.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
        for (size_t v = 0; v < land.heights.size(); ++v) land.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
        land.layers[0] = mapped("test:layer", layerMap);
        TerrainFoliage grass;
        grass.parts = {{plant, material(r, "test:leaf", {0.2f, 0.5f, 0.15f}), glm::mat4(1.0f)}};
        grass.density.assign(land.heights.size(), 255);
        land.foliage = {grass};
        const EntityId ground = scene.createEntity();
        scene.add(ground, Transform{});
        scene.add(ground, Terrain{r.add(std::move(land), "test:land"), true});
        for (const Late which : {Late::Map, Late::Plant, Late::LayerMap, Late::Further}) {
            if (which != late) decoded(which);
        }
    };
    const auto up = [&](auto handle) { return screen.gl().isUploaded(handle, r.get(handle).version()); };

    // It lands once all else rests two frames running, as ArrivalStages::miscounted judges: no frame work wanted, no bake or sky's light under way.
    int rested = 0;
    int lands  = 0;
    ArrivalStages::Stage heldAt = ArrivalStages::Stage::Over;  // The stage the screen waited at as it landed.
    int lifted = 0;
    bool whole = false;  // Whether each was up as the screen lifted.
    arrival.play([&] { yard(screen.scene(), r); }, build, [&](int after) {
        if (!arrival.covered()) {
            lifted = after;
            whole  = up(map) && up(layerMap) && up(plant) && up(further);
            return true;
        }
        if (lands > 0) return false;
        const bool rests = screen.game().engine().work().rests() && screen.readiness().rests;
        rested = rests ? rested + 1 : 0;
        if (rested < 2) return false;
        const ArrivalStages* arriving = screen.game().engine().sceneChange().arriving();
        lands  = after;
        heldAt = arriving ? arriving->stage() : ArrivalStages::Stage::Over;
        decoded(late);
        return false;
    });

    std::printf("  landed in frame %d, lifted in frame %d\n", lands, lifted);
    REQUIRE(lands > 0);
    CHECK(heldAt == ArrivalStages::Stage::Loads);
    CHECK(lifted > lands);
    CHECK(whole);
}

} // namespace

TEST("a world keeps its screen while the map of a material still decodes, until it is up") {
    keepsItsScreen(Late::Map);
}

TEST("a world keeps its screen while the map of its terrain's layer still decodes, until it is up") {
    keepsItsScreen(Late::LayerMap);
}

TEST("a world keeps its screen while its plant's mesh still decodes, until it is up") {
    keepsItsScreen(Late::Plant);
}

TEST("a world keeps its screen while its plant mesh's further level still decodes, until it is up") {
    keepsItsScreen(Late::Further);
}

TEST("a world arriving behind the loading screen is drawn there for what it adds: of a crowd of one look, one") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    yard(scene, screen.resources());

    constexpr uint32_t CROWD = 4096;
    uint32_t drawn = 0;
    screen.play(UNDER_WAY + SLOWED, [&](int frame) {
        if (frame == UNDER_WAY) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            crowdedYard(scene, screen.resources(), CROWD, false);
        }
        if (frame <= UNDER_WAY || !reached(screen, ArrivalStages::Stage::Captures)) return;
        drawn = screen.gl().warming().done();
        screen.finish();
    }, 16);

    // Each of the yard's four objects adds a material, and the first of the crowd its own.
    CHECK(drawn == 5u);
}

TEST("things new to a world behind the loading screen past its frames' share are drawn over frames, and said done as they are drawn") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    // Slow, so each frame's slice is the warming's least: one thing.
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    yard(scene, screen.resources());

    // Another world arrives, the yard and cubes each of its own material.
    constexpr uint32_t LOOKS = 4;
    uint32_t owed = 0;  // The things left as the frame before ended.
    uint32_t said = 0;  // The frames in which the count fell.
    bool whole = false;
    screen.play(UNDER_WAY + SLOWED, [&](int frame) {
        const SceneChange& change = screen.game().engine().sceneChange();
        if (frame == UNDER_WAY) {
            scene.clear();
            screen.game().engine().sceneChange().coverUntilReady();
            crowdedYard(scene, screen.resources(), LOOKS, true);
            return;
        }
        if (frame < UNDER_WAY) return;
        const Arrival& arrival = change.arrival();
        const uint32_t left    = arrival.total - arrival.done;
        if (reached(screen, ArrivalStages::Stage::Warming)) said += left < owed ? 1 : 0;
        owed  = left;
        whole = reached(screen, ArrivalStages::Stage::Captures);
        if (whole) screen.finish();
    }, 16);

    REQUIRE(whole);
    CHECK(said >= LOOKS);
}

TEST("a slice of a world drawn behind the loading screen allocates nothing, once one as large was drawn") {
    Screen screen;
    Scene& scene = screen.scene();
    screen.game().engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    // Slow, so every slice is the warming's least; the first world's slices grow the frame's lists as large as the second's need.
    screen.game().engine().addSystem<SlowWork>(SystemStage::Transform);
    yard(scene, screen.resources());

    // Two worlds of cubes with a material each arrive in turn; the second's allocations are kept for each frame from its first slice until it is drawn whole.
    constexpr uint32_t SLICES = 6;
    const auto arrive = [&] {
        scene.clear();
        screen.game().engine().sceneChange().coverUntilReady();
        crowdedYard(scene, screen.resources(), SLICES, true);
    };
    std::vector<uint64_t> frames;
    frames.reserve(UNDER_WAY + 2 * SLOWED);  // ahead, or its own growth would count
    uint64_t last = 0;
    int world     = 0;       // the worlds arrived
    bool begun    = false;   // whether its first slice was drawn
    bool whole    = false;
    screen.play(UNDER_WAY + 2 * SLOWED, [&](int frame) {
        const uint64_t now = allocations();
        const GLWarming& warming = screen.gl().warming();
        if (begun && !whole) frames.push_back(now - last);
        const bool warmed = reached(screen, ArrivalStages::Stage::Captures);
        if (world == 2) {
            begun = begun || warming.done() > 0;
            whole = whole || warmed;
            // Its frames are counted until then; more would only cost time.
            if (whole) screen.finish();
        }
        if (frame == UNDER_WAY || (world == 1 && warmed)) {
            arrive();
            ++world;
        }
        last = allocations();
    }, 16);

    // Each slice of it as large as the first world's were: none allocates.
    REQUIRE(whole);
    REQUIRE(frames.size() >= SLICES);
    for (const uint64_t made : frames) CHECK(made == 0u);
}
