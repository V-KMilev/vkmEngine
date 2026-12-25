// What a frame hands the render backend in its RenderView.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "base/fnv1a.h"
#include "base/reflect/field_count.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/splash_frame.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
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
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"
#include "system/loading/loading_system.h"
#include "system/render/decal_table.h"
#include "system/render/render_backend.h"
#include "system/render/render_limits.h"
#include "system/render/render_system.h"
#include "system/render/render_view.h"
#include "system/terrain/terrain_system.h"
#include "system/visibility/visibility_system.h"

#include "harness/backend.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/rig.h"
#include "harness/scratch.h"
#include "harness/watch.h"
#include "harness/workers.h"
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
                l.decals.laying,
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
                           && last.loading == ctx.loading && *last.settings == ctx.graphics.settings()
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
    Decal decal;
    decal.material = game.resources().add(MaterialAsset{}, "test:paint");
    scene.add(part(), decal);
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
    DecalTable decals;
    const auto look = [&] {
        beginWork(frame);
        cull.update(frame);
        view.build(frame.scene, frame, decals);
    };

    look();
    REQUIRE(view.lists.lights.size() == 1);
    frame.scene.get<Camera>(eye).active = false;
    look();
    CHECK(view.lists.lights.empty());

    frame.scene.get<Camera>(eye).active = true;
    beginWork(frame);
    cull.update(frame);
    const uint64_t before = allocations();
    view.build(frame.scene, frame, decals);
    CHECK(allocations() - before == 0);
    CHECK(view.lists.lights.size() == 1);
}

TEST("an outlined mesh beside a terrain's plants and chunks is outlined, as the object it is past them") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    frame.scene.add(eye, Transform{});
    frame.scene.add(eye, Camera{});
    const MeshHandle cube = frame.resources.add(engineShape(EngineShapes::CUBE), "test:cube");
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
    frame.terrain = &terrain;

    VisibilitySystem cull;
    RenderView view;
    DecalTable decals;
    cull.update(frame);
    view.build(frame.scene, frame, decals);
    const Visibility& seen = *frame.visibility;
    REQUIRE(seen.meshFirst == 3u);
    REQUIRE(view.lists.outlines.size() == 1);
    CHECK(view.lists.outlines[0].object == seen.meshFirst);
    CHECK(seen.entities[view.lists.outlines[0].object] == picked);
}

TEST("the loading screen draws only while it shows and no splash does, and covers the world only when whole") {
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
    DecalTable decals;
    for (int look = 0; look < 2; ++look) {
        beginWork(frame);
        cull.update(frame);
        view.build(frame.scene, frame, decals);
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

TEST("where baked lights take every place of a frame, no live one shines, not even beside the eye, and it says so once") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    frame.scene.add(eye, Transform{});
    frame.scene.add(eye, Camera{});

    const EntityId torch = frame.scene.createEntity();
    frame.scene.add(torch, Transform{});
    frame.scene.add(torch, generateLight(LightType::Point));
    Light baked = generateLight(LightType::Point);
    baked.shadows = LightShadows::Baked;
    Transform beyond;
    beyond.position = {0.0f, 0.0f, -10000.0f};
    for (uint32_t k = 0; k < Config::MAX_LIGHTS; ++k) {
        const EntityId lamp = frame.scene.createEntity();
        frame.scene.add(lamp, beyond);
        frame.scene.add(lamp, baked);
    }

    VisibilitySystem cull;
    RenderView view;
    DecalTable decals;
    for (int look = 0; look < 2; ++look) {
        beginWork(frame);
        cull.update(frame);
        view.build(frame.scene, frame, decals);
    }

    CHECK(view.lists.lights.size() == Config::MAX_LIGHTS);
    for (const LightData& light : view.lists.lights) CHECK(light.entitySlot != torch.slot());
    CHECK(countInLog("so no other one shines") == 1);
    CHECK(countInLog("farthest from the eye are left out") == 0);
}

TEST("a scene's decals come with the box around them and the median of their widest sides, and a box of no volume lays nothing") {
    World frame;
    frame.chrome.viewport = {0, 0, 320, 180};
    const EntityId eye = frame.scene.createEntity();
    frame.scene.add(eye, Transform{});
    frame.scene.add(eye, Camera{});

    // Cubes 1, 4 and 2 across ahead of the eye, and a flat one that holds nothing.
    const MaterialHandle paint = frame.resources.add(MaterialAsset{}, "test:paint");
    const auto decal = [&](const glm::vec3& at, const glm::vec3& size) {
        const EntityId id = frame.scene.createEntity();
        Transform pose;
        pose.position = at;
        pose.scale    = size;
        frame.scene.add(id, pose);
        Decal made;
        made.material = paint;
        frame.scene.add(id, made);
    };
    decal({-2.0f, 0.0f, -6.0f}, glm::vec3(1.0f));
    decal({2.0f, 0.0f, -6.0f}, glm::vec3(4.0f));
    decal({0.0f, 0.0f, -6.0f}, glm::vec3(2.0f));
    decal({0.0f, 1.0f, -6.0f}, {8.0f, 8.0f, 0.0f});

    VisibilitySystem cull;
    RenderView view;
    DecalTable decals;
    cull.update(frame);
    view.build(frame.scene, frame, decals);

    const DecalSet& set = view.lists.decals;
    REQUIRE(set.records);
    CHECK(set.records->size() == 4u);
    CHECK(set.laying == 3u);
    CHECK(set.records->back().landsOn == 0u);
    CHECK(set.size == 2.0f);
    CHECK(set.bounds.min == glm::vec3(-2.5f, -2.0f, -8.0f));
    CHECK(set.bounds.max == glm::vec3(4.0f, 2.0f, -4.0f));
}

TEST("a host that frees pixels frees those a file's read gave, once the backend took them or at once on a server, and keeps those made or changed in code") {
    const auto play = [](Game& game) {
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
    };
    Game drawn;
    std::vector<Recorder::Seen> frames;
    drawn.systems().render.setBackend(std::make_unique<Recorder>(frames), drawn.engine().window());
    drawn.systems().render.setFreesPixels(true);
    play(drawn);

    Game server(60, Vkm::App::Shows::Nothing);
    play(server);
}

namespace {

// Made field by field, as a struct's padding holds no value.
class ViewHash {
    public:
        template<typename T, std::enable_if_t<std::is_arithmetic_v<T> || std::is_enum_v<T>, int> = 0>
        void add(T value) { m_value = fnv1a64Bytes(&value, sizeof value, m_value); }

        template<glm::length_t L, typename T, glm::qualifier Q>
        void add(const glm::vec<L, T, Q>& v) {
            for (glm::length_t i = 0; i < L; ++i) add(v[i]);
        }

        template<glm::length_t C, glm::length_t R, typename T, glm::qualifier Q>
        void add(const glm::mat<C, R, T, Q>& m) {
            for (glm::length_t i = 0; i < C; ++i) add(m[i]);
        }

        template<typename Asset>
        void add(const Handle<Asset>& handle) { add(handle.id()); }

        template<typename T>
        void add(const std::optional<T>& value) {
            add(value.has_value());
            if (value) add(*value);
        }

        template<typename T>
        void add(const std::vector<T>& list) {
            add(list.size());
            for (const T& item : list) add(item);
        }

        template<typename T, size_t N>
        void add(const std::array<T, N>& list) {
            for (const T& item : list) add(item);
        }

        template<typename T>
        void add(const PagedArray<T>& list) {
            add(list.size());
            for (size_t i = 0; i < list.size(); ++i) add(list[i]);
        }

        void add(const CameraData& c) {
            static_assert(Reflect::FIELD_COUNT<CameraData> == 10, "a field added is one the hash takes");
            add(c.view);
            add(c.projection);
            add(c.viewProjection);
            add(c.invProjection);
            add(c.invView);
            add(c.invViewProj);
            add(c.position);
            add(c.viewmodelViewProjection);
            add(c.zNear);
            add(c.zFar);
        }

        void add(const LightData& l) {
            static_assert(Reflect::FIELD_COUNT<LightData> == 15, "a field added is one the hash takes");
            add(l.type);
            add(l.entitySlot);
            add(l.color);
            add(l.intensity);
            add(l.wave);
            add(l.position);
            add(l.direction);
            add(l.radius);
            add(l.innerConeAngle);
            add(l.outerConeAngle);
            add(l.shadows);
            add(l.shadowDistance);
            add(l.shadowPriority);
            add(l.sourceRadius);
            add(l.inCaptures);
        }

        void add(const ProbeData& p) {
            static_assert(Reflect::FIELD_COUNT<ProbeData> == 4, "a field added is one the hash takes");
            add(p.position);
            add(p.halfExtents);
            add(p.falloff);
            add(p.entitySlot);
        }

        void add(const IrradianceVolumeData& v) {
            static_assert(
                Reflect::FIELD_COUNT<IrradianceVolumeData> == 7,
                "a field added is one the hash takes"
            );
            add(v.center);
            add(v.halfExtents);
            add(v.resolutionX);
            add(v.resolutionY);
            add(v.resolutionZ);
            add(v.intensity);
            add(v.blendDistance);
        }

        void add(const DecalData& d) {
            static_assert(Reflect::FIELD_COUNT<DecalData> == 8, "a field added is one the hash takes");
            for (const glm::vec4& row : d.toBox) add(row);
            add(d.tint);
            add(d.angleFade);
            add(d.material);
            add(d.landsOn);
            add(d.pad);
        }

        void add(const DecalSet& s) {
            static_assert(Reflect::FIELD_COUNT<DecalSet> == 10, "a field added is one the hash takes");
            static const std::vector<DecalData>      NO_RECORDS;
            static const std::vector<MaterialHandle> NO_MATERIALS;
            add(s.records ? *s.records : NO_RECORDS);
            add(s.materials ? *s.materials : NO_MATERIALS);
            add(s.first);
            add(s.laying);
            add(s.bounds);
            add(s.size);
            // Not the source: each run's table takes a new one.
            add(s.version);
            add(s.changedFirst);
            add(s.changedEnd);
        }

        void add(const OutlineData& o) {
            static_assert(Reflect::FIELD_COUNT<OutlineData> == 4, "a field added is one the hash takes");
            add(o.object);
            add(o.color);
            add(o.width);
            add(o.throughWalls);
        }

        void add(const ParticleData& p) {
            static_assert(Reflect::FIELD_COUNT<ParticleData> == 6, "a field added is one the hash takes");
            add(p.positionSize);
            add(p.color);
            add(p.params);
            add(p.uvRect);
            add(p.trail);
            add(p.uvNext);
        }

        void add(const ParticleStrip& s) {
            static_assert(Reflect::FIELD_COUNT<ParticleStrip> == 3, "a field added is one the hash takes");
            add(s.first);
            add(s.count);
            add(s.texture);
        }

        void add(const StripPoint& p) {
            static_assert(Reflect::FIELD_COUNT<StripPoint> == 4, "a field added is one the hash takes");
            add(p.positionWidth);
            add(p.color);
            add(p.params);
            add(p.look);
        }

        void add(const ParticleLists& l) {
            static_assert(Reflect::FIELD_COUNT<ParticleLists> == 2, "a list added is one the hash takes");
            add(l.billboards);
            add(l.strips);
        }

        void add(const Math::AABB& box) {
            add(box.min);
            add(box.max);
        }

        void add(const ObjectDraw& d) {
            static_assert(Reflect::FIELD_COUNT<ObjectDraw> == 6, "a field added is one the hash takes");
            add(d.mesh);
            add(d.material);
            add(d.skinCount);
            add(d.water);
            add(d.viewmodel);
            add(d.fixed);
        }

        void add(const ObjectLevel& l) {
            add(l.mesh);
            add(l.from);
        }

        void add(const ObjectFade& f) {
            static_assert(Reflect::FIELD_COUNT<ObjectFade> == 3, "a field added is one the hash takes");
            add(f.next);
            add(f.amount);
            add(f.taken);
        }

        void add(const RenderObjects& o) {
            add(o.models);
            add(o.bounds);
            add(o.draws);
            add(o.skinFirst);
            add(o.keys);
            add(o.bases);
            add(o.levels);
            add(o.fades);
            add(o.visible);
            add(o.scene);
            add(o.changed);
            add(o.remade);
            add(o.fixedCasterCount);
            add(o.casterCount);
            add(o.allChanged);
            add(o.fixedSerial);
            add(o.serial);
        }

        uint64_t value() const { return m_value; }

    private:
        uint64_t m_value = FNV1A_OFFSET_BASIS;
};

// What a frame handed the backend: a hash for each kind of product, and how many of each it held.
struct Products {
    uint64_t camera    = 0;
    uint64_t lights    = 0;
    uint64_t decals    = 0;
    uint64_t outlines  = 0;
    uint64_t particles = 0;
    uint64_t bones     = 0;
    uint64_t objects   = 0;

    size_t lightCount    = 0;
    size_t decalCount    = 0;
    size_t outlineCount  = 0;
    size_t particleCount = 0;
    size_t boneCount     = 0;
    size_t visibleCount  = 0;

    bool operator==(const Products& other) const {
        return camera == other.camera && lights == other.lights && decals == other.decals
            && outlines == other.outlines && particles == other.particles && bones == other.bones
            && objects == other.objects;
    }
};

template<typename... Parts>
uint64_t hashOf(const Parts&... parts) {
    ViewHash hash;
    (hash.add(parts), ...);
    return hash.value();
}

// The wall clock's frameSeconds is left out, as it differs in every run.
class ProductRecorder : public BlankBackend {
    public:
        explicit ProductRecorder(std::vector<Products>& frames) : m_frames(frames) {}
        ~ProductRecorder() override = default;

        ProductRecorder(const ProductRecorder& other) = delete;
        ProductRecorder& operator=(const ProductRecorder& other) = delete;

        ProductRecorder(ProductRecorder && other) = delete;
        ProductRecorder& operator=(ProductRecorder && other) = delete;

    public:
        void render(const RenderView& view, const ResourceManager&) override {
            const RenderView::SceneLists& l = view.lists;
            static const std::vector<glm::mat4> NO_BONES;
            const std::vector<glm::mat4>& bones = l.skinMatrices ? *l.skinMatrices : NO_BONES;
            Products seen;
            seen.camera    = hashOf(view.hasCamera, view.camera, view.worldSeconds);
            seen.lights    = hashOf(l.lights, l.keyIndex, l.probes, l.irradianceVolume);
            seen.decals    = hashOf(l.decals);
            seen.outlines  = hashOf(l.outlines);
            seen.particles = hashOf(l.particles, l.stripPoints, l.particleTextures);
            seen.bones     = hashOf(bones);
            if (const RenderObjects* objects = view.objects) {
                seen.objects      = hashOf(*objects);
                seen.visibleCount = objects->visible.size();
            }
            seen.lightCount   = l.lights.size();
            seen.decalCount   = l.decals.laying;
            seen.outlineCount = l.outlines.size();
            for (const ParticleLists& blend : l.particles) seen.particleCount += blend.billboards.size();
            seen.boneCount = bones.size();
            m_frames.push_back(seen);
        }

    private:
        std::vector<Products>& m_frames;
};

constexpr int CROWD_SIDE      = 8;   ///< Groups along each side of the crowd's square.
constexpr int GROUP_CUBES     = 63;  ///< The cubes each group carries.
constexpr int CROWD_RIGS      = 48;
constexpr int CROWD_MATERIALS = 8;
constexpr int CROWD_FRAMES    = 90;

// Large enough that each of a frame's loops is shared with the pool: groups of cubes, lamps, a decal and some flames that an Animation turns and lifts, and rigs that play clips out of step.
void layCrowd(Game& game) {
    Scene& scene = game.scene();
    ResourceManager& resources = game.resources();
    const EntityId eye = scene.createEntity();
    Transform pose;
    pose.position = {0.0f, 12.0f, 70.0f};
    scene.add(eye, pose);
    scene.add(eye, Camera{});

    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    std::vector<MaterialHandle> materials;
    for (int m = 0; m < CROWD_MATERIALS; ++m) {
        materials.push_back(resources.add(MaterialAsset{}, "test:paint" + std::to_string(m)));
    }
    const auto under = [&](EntityId group, const glm::vec3& at) {
        const EntityId id = scene.createEntity();
        Transform local;
        local.position = at;
        scene.add(id, local);
        HierarchyOperations::setParent(scene, id, group);
        return id;
    };

    for (int g = 0; g < CROWD_SIDE * CROWD_SIDE; ++g) {
        const auto column = static_cast<float>(g % CROWD_SIDE);
        const auto row    = static_cast<float>(g / CROWD_SIDE);
        const glm::vec3 at(24.0f * column - 84.0f, 0.0f, 48.0f - 24.0f * row);
        const EntityId group = scene.createEntity();
        Transform place;
        place.position = at;
        scene.add(group, place);
        const glm::vec3 up(0.0f, 1.0f, 0.0f);
        Animation turn;
        for (int k = 0; k <= 4; ++k) {
            const float t = static_cast<float>(k);
            turn.rotation.addKeyframe(t, glm::angleAxis(glm::radians(90.0f * t), up));
        }
        turn.position.addKeyframe(0.0f, at);
        turn.position.addKeyframe(2.0f, at + glm::vec3(0.0f, 2.0f, 0.0f));
        turn.position.addKeyframe(4.0f, at);
        turn.time = 0.05f * static_cast<float>(g);
        scene.add(group, turn);

        for (int c = 0; c < GROUP_CUBES; ++c) {
            const EntityId piece = under(group, 1.5f * glm::vec3(c % 9 - 4, c / 9, 0));
            Mesh drawn;
            drawn.mesh     = cube;
            drawn.material = materials[static_cast<size_t>((g + c) % CROWD_MATERIALS)];
            scene.add(piece, drawn);
            if (c % 16 == 0) scene.add(piece, Outline{});
        }
        for (const float side : {-8.0f, 8.0f}) {
            Light lamp = generateLight(LightType::Point);
            lamp.color = glm::vec3(1.0f, 0.5f + 0.005f * static_cast<float>(g), 0.3f);
            scene.add(under(group, {side, 3.0f, 2.0f}), lamp);
        }
        Decal mark;
        mark.material = materials[static_cast<size_t>(g % CROWD_MATERIALS)];
        scene.add(under(group, {0.0f, 0.0f, 3.0f}), mark);
        if (g % 4 == 0) {
            ParticleEmitter flames;
            flames.rate = 120.0f;
            scene.add(under(group, {0.0f, 12.0f, 0.0f}), flames);
        }
    }

    const SkeletonHandle rig = addRig(resources);
    const AnimationClipHandle clips[] = {
        addTurn(resources, "test:turn", 0.0f, 90.0f),
        addTurn(resources, "test:sway", -30.0f, 30.0f, 0.5f),
    };
    for (int r = 0; r < CROWD_RIGS; ++r) {
        const glm::vec3 spot  = glm::vec3(-12.0f, 0.0f, 20.0f) + 2.0f * glm::vec3(r % 12, 0, -(r / 12));
        const EntityId walker = addCharacter(scene, rig, clips[r % 2], spot);
        scene.get<Animator>(walker).time = 0.03f * static_cast<float>(r);
    }
}

enum class Workers {
    Free,  ///< The pool shares each loop that is worth it.
    Held,  ///< Every worker is busy, so each loop runs whole on the thread that starts it.
};

std::vector<Products> playCrowd(Workers workers) {
    Game game;
    std::vector<Products> frames;
    game.systems().render.setBackend(std::make_unique<ProductRecorder>(frames), game.engine().window());
    layCrowd(game);
    std::optional<HeldWorkers> held;
    if (workers == Workers::Held) held.emplace();
    game.run(CROWD_FRAMES);
    return frames;
}

// The crowd's frames with the loops shared are those of a run without, product for product.
void checkCrowdAtThisPool() {
    const std::vector<Products> alone = playCrowd(Workers::Held);
    REQUIRE(alone.size() == static_cast<size_t>(CROWD_FRAMES));
    // Every kind of product is there to compare.
    const Products& full = alone.back();
    REQUIRE(full.lightCount > 0);
    REQUIRE(full.decalCount > 0);
    REQUIRE(full.outlineCount > 0);
    REQUIRE(full.particleCount > 0);
    REQUIRE(full.boneCount > 0);
    REQUIRE(full.visibleCount > 0);
    // Without the threads, two runs agree.
    REQUIRE(playCrowd(Workers::Held) == alone);

    const std::vector<Products> shared = playCrowd(Workers::Free);
    REQUIRE(shared.size() == alone.size());
    const auto [seen, meant] = std::mismatch(shared.begin(), shared.end(), alone.begin());
    if (seen != shared.end()) {
        CHECK(seen->camera == meant->camera);
        CHECK(seen->lights == meant->lights);
        CHECK(seen->decals == meant->decals);
        CHECK(seen->outlines == meant->outlines);
        CHECK(seen->particles == meant->particles);
        CHECK(seen->bones == meant->bones);
        CHECK(seen->objects == meant->objects);
    }
    CHECK(seen == shared.end());
}

} // namespace

TEST("a frame hands the backend the same view with one worker as with none") {
    startPool(1);
    checkCrowdAtThisPool();
}

TEST("a frame hands the backend the same view with every worker as with none") {
    startPool(std::max<size_t>(2, logicalCpuCount() - 1));
    checkCrowdAtThisPool();
}
