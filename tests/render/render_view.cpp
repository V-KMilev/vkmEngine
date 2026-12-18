// What a frame hands the render backend in its RenderView.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/frame/arrival_stages.h"
#include "core/frame/loading_frame.h"
#include "core/frame/render_readiness.h"
#include "core/frame/splash_frame.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"
#include "core/frame/terrain_frame.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "engine_defaults.h"
#include "system/loading/loading_system.h"
#include "system/render/render_backend.h"
#include "system/render/render_limits.h"
#include "system/render/render_system.h"
#include "system/render/render_view.h"
#include "system/terrain/terrain_system.h"
#include "system/visibility/visibility_system.h"

#include "harness/backend.h"
#include "harness/check.h"
#include "harness/rig.h"
#include "harness/watch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

class Recorder : public BlankBackend {
    public:
        struct Seen {
            bool                  hasCamera   = false;
            glm::vec3             eye{0.0f};
            size_t                lights      = 0;
            size_t                particles   = 0;
            size_t                decals      = 0;
            size_t                probes      = 0;
            bool                  volume      = false;
            bool                  skinned     = false;
            bool                  debug       = false;
            bool                  made        = false;  ///< The arrival is past its terrain stage.
            const RenderSettings* settings    = nullptr;
            const Environment*    environment = nullptr;
            const UIDrawData*     ui          = nullptr;
            const UIDrawData*     cover       = nullptr;
            const SplashFrame*    splash      = nullptr;
            const LoadingFrame*   loading     = nullptr;
            const RenderObjects*  objects     = nullptr;
            uint64_t              worldEpoch  = 0;
        };

    public:
        explicit Recorder(std::vector<Seen>& frames) : m_frames(frames) {}
        ~Recorder() override = default;

        Recorder(const Recorder& other) = delete;
        Recorder& operator=(const Recorder& other) = delete;

        Recorder(Recorder && other) = delete;
        Recorder& operator=(Recorder && other) = delete;

    public:
        void render(const RenderView& view, const ResourceManager&) override {
            const RenderView::SceneLists& l = view.lists;
            m_frames.push_back({
                view.hasCamera,
                view.camera.position,
                l.lights.size(),
                l.particlesOf(ParticleBlend::Additive).billboards.size(),
                l.decals.size(),
                l.probes.size(),
                l.irradianceVolume.has_value(),
                l.skinMatrices != nullptr,
                view.debug.lines != nullptr,
                view.arrival && view.arrival->stage() > ArrivalStages::Stage::Terrain,
                view.settings,
                view.environment,
                view.ui,
                view.cover,
                view.splash,
                view.loading,
                view.objects,
                view.worldEpoch
            });
        }

    private:
        std::vector<Seen>& m_frames;
};

} // namespace

TEST("a frame without a camera hands the backend empty lists, still passing on what it borrows") {
    Game game;
    Scene& scene = game.scene();
    std::vector<Recorder::Seen> frames;
    game.systems().render.setBackend(std::make_unique<Recorder>(frames), game.engine().window());

    const EntityId eye = scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 1.0f, 10.0f};
    scene.add(eye, pose);
    scene.add(eye, Camera{});
    // Something for every list: a lamp, a fire, a posed rig and an irradiance volume.
    const EntityId lamp = scene.createEntity();
    scene.add(lamp, Transform{});
    scene.add(lamp, generateLight(LightType::Point));
    const EntityId fire = scene.createEntity();
    scene.add(fire, Transform{});
    ParticleEmitter flames;
    flames.rate = 120.0f;
    scene.add(fire, flames);
    addCharacter(scene, addRig(game.resources()), addTurn(game.resources(), "test:turn", 0.0f, 90.0f));
    const EntityId volume = scene.createEntity();
    scene.add(volume, Transform{});
    scene.add(volume, IrradianceVolume{});

    // The camera goes after frame 3; frames 4 and 5 have none.
    Watch& seen = watch(game);
    std::vector<bool> borrowed;
    game.run(5, [&](int frame) {
        const FrameContext& ctx    = seen.frame();
        const Recorder::Seen& last = frames.back();
        borrowed.push_back(last.ui == ctx.ui && last.cover == ctx.cover && last.splash == ctx.splash
                           && last.loading == ctx.loading && last.settings == &ctx.graphics.settings()
                           && last.environment == &scene.environment() && last.worldEpoch == scene.epoch()
                           && last.objects == &ctx.visibility->objects);
        if (frame == 3) scene.get<Camera>(eye).active = false;
    });

    REQUIRE(frames.size() == 5);
    const Recorder::Seen& lit = frames[2];
    CHECK(lit.hasCamera);
    CHECK(lit.lights == 1);
    CHECK(lit.particles > 0);
    CHECK(lit.skinned);
    CHECK(lit.volume);
    const Recorder::Seen& dark = frames[4];
    CHECK(!dark.hasCamera);
    CHECK(dark.lights == 0);
    CHECK(dark.particles == 0);
    CHECK(!dark.skinned);
    CHECK(!dark.volume);
    CHECK(dark.ui != nullptr);
    // The last camera stays, never a zeroed one.
    CHECK(dark.eye == lit.eye);
    CHECK(borrowed == std::vector<bool>(5, true));
}

TEST("a hidden lamp hands the backend no light, no particle and no decal, and all of them again once shown") {
    Game game;
    Scene& scene = game.scene();
    std::vector<Recorder::Seen> frames;
    game.systems().render.setBackend(std::make_unique<Recorder>(frames), game.engine().window());
    const EntityId eye = scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 1.0f, 10.0f};
    scene.add(eye, pose);
    scene.add(eye, Camera{});

    // A lamp whose light, flame and decal are its children.
    const EntityId lamp = scene.createEntity();
    scene.add(lamp, Transform{});
    const auto part = [&] {
        const EntityId id = scene.createEntity();
        scene.add(id, Transform{});
        HierarchyOperations::setParent(scene, id, lamp);
        return id;
    };
    scene.add(part(), generateLight(LightType::Point));
    ParticleEmitter flame;
    flame.rate = 120.0f;
    scene.add(part(), flame);
    scene.add(part(), Decal{});
    scene.add(lamp, Hidden{});

    // Shown after frame 3.
    game.run(5, [&](int frame) {
        if (frame == 3) scene.remove<Hidden>(lamp);
    });

    REQUIRE(frames.size() == 5);
    const Recorder::Seen& hidden = frames[2];
    CHECK(hidden.hasCamera);
    CHECK(hidden.lights == 0);
    CHECK(hidden.particles == 0);
    CHECK(hidden.decals == 0);
    const Recorder::Seen& shown = frames[4];
    CHECK(shown.lights == 1);
    CHECK(shown.particles > 0);
    CHECK(shown.decals == 1);
}

TEST("a frame without a camera empties the lists but keeps their storage, so the next with one allocates nothing") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 0.0f, 10.0f};
    frame.scene.add(eye, pose);
    frame.scene.add(eye, Camera{});
    const EntityId lamp = frame.scene.createEntity();
    frame.scene.add(lamp, Transform{});
    frame.scene.add(lamp, generateLight(LightType::Point));
    VisibilitySystem cull;
    RenderView view;
    const auto look = [&] {
        cull.update(frame.ctx);
        view.build(frame.scene, frame.ctx);
    };

    look();
    REQUIRE(view.lists.lights.size() == 1);
    frame.scene.get<Camera>(eye).active = false;
    look();
    CHECK(view.lists.lights.empty());

    frame.scene.get<Camera>(eye).active = true;
    cull.update(frame.ctx);
    const uint64_t before = allocations();
    view.build(frame.scene, frame.ctx);
    CHECK(allocations() - before == 0);
    CHECK(view.lists.lights.size() == 1);
}

TEST("an outlined mesh beside a terrain's plants and chunks is outlined, as the object it is past them") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    frame.scene.add(eye, Transform{});
    frame.scene.add(eye, Camera{});
    const MeshHandle cube = frame.resources.add(engineShape(EngineDefaults::Shapes::CUBE), "test:cube");
    const MaterialHandle stone = frame.resources.add(MaterialAsset{}, "test:stone");
    const EntityId picked = frame.scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 0.0f, -6.0f};
    frame.scene.add(picked, pose);
    Mesh drawn;
    drawn.mesh     = cube;
    drawn.material = stone;
    frame.scene.add(picked, drawn);
    frame.scene.add(picked, Outline{});

    const EntityId ground = frame.scene.createEntity();
    TerrainFrame terrain;
    TerrainChunk chunk;
    chunk.entity = ground;
    chunk.levels.fill(cube);
    chunk.material = stone;
    chunk.bounds   = {{-2.0f, -3.0f, -8.0f}, {2.0f, -2.0f, -4.0f}};
    terrain.chunks.push_back(chunk);
    TerrainPlantDraw plant;
    plant.mesh        = cube;
    plant.material    = stone;
    plant.maxDistance = 50.0f;
    plant.bounds      = {{-0.5f, -2.0f, -5.5f}, {0.5f, -1.0f, -4.5f}};
    terrain.plants.push_back(plant);
    terrain.plants.push_back(plant);
    terrain.plantGroups.push_back({0, 2, 2, plant.bounds, 50.0f, 50.0f, 1, 0});
    terrain.placements.push_back({ground, glm::mat4(1.0f), true, true, 1});
    frame.ctx.terrain = &terrain;

    VisibilitySystem cull;
    RenderView view;
    cull.update(frame.ctx);
    view.build(frame.scene, frame.ctx);
    const Visibility& seen = *frame.ctx.visibility;
    REQUIRE(seen.meshFirst == 3u);
    REQUIRE(view.lists.outlines.size() == 1);
    CHECK(view.lists.outlines[0].object == seen.meshFirst);
    CHECK(seen.entities[view.lists.outlines[0].object] == picked);
}

TEST("the loading screen draws only while it shows, no splash does and the host draws none, and covers the world only when whole") {
    RenderView view;
    LoadingFrame loading;
    SplashFrame splash;
    CHECK(!view.loadingShows());
    CHECK(!view.loadingCovers());
    CHECK(!view.splashShows());

    view.loading    = &loading;
    view.splash     = &splash;
    loading.opacity = 0.0f;
    CHECK(!view.loadingShows());
    CHECK(!view.loadingCovers());
    loading.opacity = 0.5f;
    CHECK(view.loadingShows());
    CHECK(!view.loadingCovers());
    loading.opacity = 1.0f;
    CHECK(view.loadingShows());
    CHECK(view.loadingCovers());

    // Over a splash: the screen still covers the world, but is drawn once the splash has gone.
    splash.logo.name = "logo.png";
    CHECK(view.splashShows());
    CHECK(!view.loadingShows());
    CHECK(view.loadingCovers());
    splash.logo.name.clear();
    CHECK(!view.splashShows());
    CHECK(view.loadingShows());

    // A host that draws the screen itself: the backend draws none of it, but the world stays covered.
    view.hostCover = true;
    CHECK(!view.loadingShows());
    CHECK(view.loadingCovers());
}

TEST("the renderer brings up a world behind the loading screen once its terrain is made whole, and no sooner") {
    Game game;
    game.engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    Scene& scene = game.scene();
    std::vector<Recorder::Seen> frames;
    game.systems().render.setBackend(std::make_unique<Recorder>(frames), game.engine().window());
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    scene.add(eye, Camera{});

    // Eight chunks a side, flat.
    const uint32_t side = 8 * TerrainChunks::CELLS + 1;
    TerrainAsset ground;
    ground.resolution = side;
    ground.size       = 80.0f;
    ground.heights.assign(static_cast<size_t>(side) * side, 0.0f);
    ground.weights.assign(static_cast<size_t>(side) * side * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    const EntityId land = scene.createEntity();
    scene.add(land, Transform{});
    scene.add(land, Terrain{game.resources().add(std::move(ground), "test:ground"), true});

    Watch& seen = watch(game);
    std::vector<uint32_t> owed;
    game.engine().sceneChange().coverUntilReady();
    // The cap only stops a hang.
    const int ran = game.runUntil(1 << 18, [&](int) {
        owed.push_back(seen.frame().terrain->owed);
        return frames.back().made;
    });

    REQUIRE(ran > 0);
    REQUIRE(frames.size() == owed.size());
    REQUIRE(owed.size() > 1);
    CHECK(*std::max_element(owed.begin(), owed.end()) > 0u);
    // A frame is handed the stage the frame before left.
    CHECK(owed[owed.size() - 2] == 0u);
}

TEST("past the lights a frame holds, it keeps the key light, the baked ones and those nearest the eye, as gathered, and says so once") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    frame.scene.add(eye, Transform{});
    frame.scene.add(eye, Camera{});

    // A baked lamp farthest of all, more lamps than a frame lights with the nearest made last, then the sun.
    const EntityId baked = frame.scene.createEntity();
    Transform beyond;
    beyond.position = {0.0f, 0.0f, -10000.0f};
    frame.scene.add(baked, beyond);
    Light bakedLight = generateLight(LightType::Point);
    bakedLight.shadows = LightShadows::Baked;
    frame.scene.add(baked, bakedLight);
    const uint32_t lamps = Config::MAX_LIGHTS + 44;
    for (uint32_t k = lamps; k > 0; --k) {
        const EntityId lamp = frame.scene.createEntity();
        Transform at;
        at.position = {0.0f, 0.0f, -static_cast<float>(k) * 2.0f};
        frame.scene.add(lamp, at);
        frame.scene.add(lamp, generateLight(LightType::Point));
    }
    const EntityId sun = frame.scene.createEntity();
    frame.scene.add(sun, Transform{});
    frame.scene.add(sun, generateLight(LightType::Directional));

    VisibilitySystem cull;
    RenderView view;
    for (int look = 0; look < 2; ++look) {
        cull.update(frame.ctx);
        view.build(frame.scene, frame.ctx);
    }

    REQUIRE(view.lists.lights.size() == Config::MAX_LIGHTS);
    REQUIRE(view.lists.keyLight());
    CHECK(view.lists.keyLight()->entitySlot == sun.slot());
    CHECK(view.lists.lights.front().entitySlot == baked.slot());
    // The lamps kept stay in the order gathered, farthest first.
    std::vector<float> lampsAway;
    for (const LightData& light : view.lists.lights) {
        if (light.type != LightType::Point || light.entitySlot == baked.slot()) continue;
        lampsAway.push_back(-light.position.z);
    }
    REQUIRE(lampsAway.size() == Config::MAX_LIGHTS - 2);
    CHECK(lampsAway.front() == static_cast<float>(Config::MAX_LIGHTS - 2) * 2.0f);
    CHECK(std::is_sorted(lampsAway.rbegin(), lampsAway.rend()));
    CHECK(countInLog("farthest from the eye are left out") == 1);
}

TEST("a host that frees the pixels the backend took frees those a file's read gave, and keeps those made or changed in code") {
    Game game;
    std::vector<Recorder::Seen> frames;
    game.systems().render.setBackend(std::make_unique<Recorder>(frames), game.engine().window());
    game.systems().render.setFreesUploadedPixels(true);
    ResourceManager& r = game.resources();

    TextureAsset texels;
    texels.params.width  = 2;
    texels.params.height = 2;
    texels.pixelData.assign(16, 200);
    const TextureHandle read    = r.add(TextureAsset(texels), "test:read");
    const TextureHandle made    = r.add(TextureAsset(texels), "test:made");
    const TextureHandle changed = r.add(TextureAsset(texels), "test:changed");
    r.markRead(read);
    r.markRead(changed);
    r.commit(changed, GridRegion{0, 0, 0, 0});

    game.run(1);
    CHECK(r.get(read).pixelData.empty());
    CHECK(r.get(made).pixelData.size() == 16u);
    CHECK(r.get(changed).pixelData.size() == 16u);
}
