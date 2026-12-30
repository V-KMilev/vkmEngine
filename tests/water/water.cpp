// Where water is, its waves, and what floats on it.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/landscape/water.h"
#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/scene/scene_serializer.h"
#include "core/frame/water/swell.h"
#include "core/frame/water/wave_surface.h"
#include "core/frame/weather/weather_data.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/collider_fit.h"
#include "system/physics/query.h"
#include "system/water/water_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

EntityId addWater(
    Scene& scene,
    ResourceManager& resources,
    const glm::vec3& at,
    const glm::vec2& size,
    const Water& water,
    float spacing = 2.0f,
    const glm::quat& turn = glm::quat(1.0f, 0.0f, 0.0f, 0.0f)
) {
    const uint32_t across = std::max(1u, static_cast<uint32_t>(size.x / spacing));
    const uint32_t deep   = std::max(1u, static_cast<uint32_t>(size.y / spacing));
    const EntityId id     = scene.createEntity();
    Transform pose;
    pose.position = at;
    pose.rotation = turn;
    scene.add(id, pose);
    // The water's cells follow the size of these triangles.
    MeshAsset grid;
    for (uint32_t j = 0; j <= deep; ++j) {
        for (uint32_t i = 0; i <= across; ++i) {
            const glm::vec2 uv(
                static_cast<float>(i) / static_cast<float>(across),
                static_cast<float>(j) / static_cast<float>(deep)
            );
            const glm::vec3 corner((uv.x - 0.5f) * size.x, 0.0f, (uv.y - 0.5f) * size.y);
            grid.vertices.push_back({corner, {0.0f, 1.0f, 0.0f}, uv, {1.0f, 0.0f, 0.0f, -1.0f}});
        }
    }
    for (uint32_t j = 0; j < deep; ++j) {
        for (uint32_t i = 0; i < across; ++i) {
            const uint32_t a = j * (across + 1) + i;
            const uint32_t b = a + across + 1;
            grid.indices.insert(grid.indices.end(), {a, b + 1, a + 1, b + 1, a, b});
        }
    }
    grid.computeAndSetBounds();
    Mesh mesh;
    mesh.mesh = resources.add(std::move(grid), "test:water" + std::to_string(id.slot()));
    scene.add(id, mesh);
    scene.add(id, water);
    return id;
}

Water pond(float depth, float flow = 0.0f) {
    Water water;
    water.depth = depth;
    water.flow  = flow;
    return water;
}

Water sea(float waves = 1.0f) {
    Water water;
    water.waves = waves;
    water.depth = 0.0f;
    return water;
}

// Where a box that reaches @p reach below its middle rests on water at @p level: with 1 / buoyancy of it under. That is near, not exact: the lift a tick gives against the pull spread over the step's sub-steps holds the box 9 mm higher where it reaches 0.25 m.
float restingAt(float level, float reach, const Buoyancy& buoyant) {
    return level + reach - 2.0f * reach / buoyant.buoyancy;
}

// How far the box's own up leans from @p up, in radians.
float leanFrom(const glm::quat& rotation, const glm::vec3& up) {
    const glm::vec3 own = rotation * glm::vec3(0.0f, 1.0f, 0.0f);
    return std::atan2(glm::length(glm::cross(own, up)), glm::dot(own, up));
}

// A slow righting, as a long hull has.
const Buoyancy SLOW_RIGHTING{2.0f, 0.8f, 1.5f};

float roughness(const WaterData& water, float rest = 0.0f) {
    double sum = 0.0;
    int count  = 0;
    for (int i = 0; i < 24; ++i) {
        for (int j = 0; j < 24; ++j) {
            const WaterSample s = water.at({-60.0f + i * 5.3f, 20.0f, -60.0f + j * 5.3f});
            sum += double(s.surface - rest) * (s.surface - rest);
            ++count;
        }
    }
    return float(std::sqrt(sum / count));
}

float seaRoughness(const WaveSettings& settings, float share = 1.0f) {
    World frame;
    WaterSystem system;
    frame.scene.environment().waves = settings;
    addWater(frame.scene, frame.resources, glm::vec3(0.0f), {400.0f, 400.0f}, sea(share));
    system.update(frame);
    return roughness(frame.scene.state<WaterData>());
}

} // namespace

TEST("WaterData::at says which water a point is in, its surface, normal and flow, for a pond and the sea alike") {
    World frame;
    WaterSystem system;
    Scene& scene = frame.scene;
    const EntityId open = addWater(scene, frame.resources, glm::vec3(0.0f), {200.0f, 200.0f}, sea(0.0f));
    // A pond, 2 m deep, on a hill 5 m up, with water that runs at 1.5 m/s. Then the same pond, turned by a quarter.
    const EntityId hill = addWater(
        scene,
        frame.resources,
        {50.0f, 5.0f, 0.0f},
        {10.0f, 10.0f},
        pond(2.0f, 1.5f),
        1.0f
    );
    const glm::quat quarter = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId turned   = addWater(
        scene,
        frame.resources,
        {-50.0f, 5.0f, 0.0f},
        {10.0f, 10.0f},
        pond(2.0f, 1.5f),
        1.0f,
        quarter
    );
    system.update(frame);
    const WaterData& water = scene.state<WaterData>();

    const WaterSample inPond = water.at({50.0f, 4.5f, 1.0f});
    CHECK(inPond.found);
    CHECK(inPond.wet);
    CHECK(inPond.body == hill);
    CHECK_NEAR(inPond.surface, 5.0f, 1e-4f);
    CHECK_NEAR(inPond.normal, glm::vec3(0.0f, 1.0f, 0.0f), 1e-4f);
    CHECK_NEAR(glm::length(inPond.flow), 1.5f, 1e-3f);
    CHECK(inPond.flow.y == 0.0f);
    // The flow runs along the mesh, so it turns with the pond.
    CHECK_NEAR(water.at({-50.0f, 4.5f, 1.0f}).flow, quarter * inPond.flow, 1e-3f);
    CHECK(water.at({-50.0f, 4.5f, 1.0f}).body == turned);

    // Under the pond's bottom, the water is the sea, whose surface is lower, so the point is dry.
    const WaterSample underPond = water.at({50.0f, 2.0f, 1.0f});
    CHECK(underPond.found);
    CHECK(!underPond.wet);
    CHECK(underPond.body == open);
    CHECK_NEAR(underPond.surface, 0.0f, 1e-4f);

    const WaterSample deep = water.at({10.0f, -300.0f, 10.0f});
    CHECK(deep.wet);
    CHECK(deep.body == open);
    CHECK(deep.flow == glm::vec3(0.0f));
    const WaterSample above = water.at({10.0f, 3.0f, 10.0f});
    CHECK(above.found);
    CHECK(!above.wet);

    CHECK(!water.at({500.0f, -1.0f, 500.0f}).found);
}

TEST("a river strip is water along its whole middle, one quad wide or many, an inlet off a pond too, and water too narrow for its cells is said") {
    struct Strip {
        glm::vec2 size;
        float     spacing;
    };
    const Strip strips[] = {{{1000.0f, 10.0f}, 1000.0f}, {{200.0f, 10.0f}, 200.0f}, {{10000.0f, 5.0f}, 5.0f}};
    for (const Strip& strip : strips) {
        World frame;
        WaterSystem system;
        addWater(frame.scene, frame.resources, glm::vec3(0.0f), strip.size, pond(2.0f), strip.spacing);
        system.update(frame);
        const WaterData& water = frame.scene.state<WaterData>();
        for (float x = -0.45f * strip.size.x; x <= 0.45f * strip.size.x; x += strip.size.x / 20.0f) {
            CHECK(water.at({x, -0.5f, 0.0f}).wet);
        }
    }

    // A pond of two triangles, 20 m across, with an inlet half a meter wide, which cells as large as the triangles would miss.
    {
        World frame;
        WaterSystem system;
        MeshAsset shore;
        const auto corner = [&](float x, float z) {
            shore.vertices.push_back({{x, 0.0f, z}, {0.0f, 1.0f, 0.0f}, {x, z}, {1.0f, 0.0f, 0.0f, -1.0f}});
            return static_cast<uint32_t>(shore.vertices.size() - 1);
        };
        const uint32_t p0 = corner(-10.0f, -10.0f), p1 = corner(10.0f, -10.0f);
        const uint32_t p2 = corner(10.0f, 10.0f), p3 = corner(-10.0f, 10.0f);
        shore.indices = {p0, p2, p1, p0, p3, p2};
        for (int k = 0; k < 10; ++k) {
            const float x    = 10.0f + static_cast<float>(k);
            const uint32_t a = corner(x, -0.25f), b = corner(x, 0.25f);
            const uint32_t c = corner(x + 1.0f, -0.25f), d = corner(x + 1.0f, 0.25f);
            shore.indices.insert(shore.indices.end(), {a, d, c, a, b, d});
        }
        shore.computeAndSetBounds();
        const EntityId id = frame.scene.createEntity();
        frame.scene.add(id, Transform{});
        Mesh mesh;
        mesh.mesh = frame.resources.add(std::move(shore), "test:inlet");
        frame.scene.add(id, mesh);
        frame.scene.add(id, pond(2.0f));
        system.update(frame);
        const WaterData& water = frame.scene.state<WaterData>();
        CHECK(water.at({0.0f, -0.5f, 0.0f}).wet);
        for (float x = 10.5f; x < 20.0f; x += 1.0f) CHECK(water.at({x, -0.5f, 0.0f}).wet);
        CHECK(!water.at({15.0f, -0.5f, 1.0f}).wet);
    }
    CHECK(countInLog("lie on none") == 0);

    // A basin half a meter across, with triangles under a millimeter wide. A face is judged edge-on by its own area.
    {
        World frame;
        WaterSystem system;
        addWater(frame.scene, frame.resources, glm::vec3(0.0f), {0.5f, 0.5f}, pond(0.1f), 0.0008f);
        system.update(frame);
        const WaterData& water = frame.scene.state<WaterData>();
        CHECK(water.at({0.1f, -0.05f, -0.1f}).wet);
        CHECK(!water.at({0.4f, -0.05f, 0.0f}).wet);
    }

    // Long and diagonal, so its box would hold too many cells, and they are made wider than the strip.
    World frame;
    WaterSystem system;
    const glm::quat across = glm::angleAxis(glm::quarter_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));
    addWater(frame.scene, frame.resources, glm::vec3(0.0f), {10000.0f, 5.0f}, pond(2.0f), 5.0f, across);
    system.update(frame);
    system.update(frame);
    CHECK(countInLog("lie on none") == 1);
}

TEST("the water over a world point is the water resting under it, to a millimeter, in a calm sea and the fiercest wind") {
    struct Sea {
        float wind;
        float choppiness;
    };
    for (const Sea& sea : {Sea{8.0f, 0.7f}, Sea{40.0f, 1.0f}}) {
        WaveSettings waves;
        waves.shape.windSpeed  = sea.wind;
        waves.shape.choppiness = sea.choppiness;
        waves.shape.fetch      = 2000.0f;
        const WaveSurface surface = WaveSurface::at(Swell::of(waves.shape), waves, 37.25);

        // A wave carries the water that rests at one point to another, where the surface gives its height.
        float worst = 0.0f;
        for (float x = -128.0f; x < 128.0f; x += 2.0f) {
            for (float z = -128.0f; z < 128.0f; z += 2.0f) {
                const glm::vec3 moved = surface.displacement({x, z});
                const glm::vec2 over  = glm::vec2(x + moved.x, z + moved.z);
                worst = std::max(worst, std::abs(surface.heightAt(over) - moved.y));
            }
        }
        CHECK(worst <= WaveSurface::INVERSE_TOLERANCE);
    }
}

TEST("the sea ten hours on is the sea a loop later and a loop's remainder in, to the bit") {
    WaveSettings waves;
    waves.shape.windSpeed = 10.0f;
    const auto swell = Swell::of(waves.shape);
    // Ten hours and a share of a second that no float at ten hours holds.
    constexpr double LATE   = 10.0 * 3600.0 + 0.3;
    const WaveSurface late  = WaveSurface::at(swell, waves, LATE);
    const WaveSurface later = WaveSurface::at(swell, waves, LATE + WaveSpectrum::LOOP);
    const WaveSurface early = WaveSurface::at(swell, waves, std::fmod(LATE, WaveSpectrum::LOOP));
    for (float x = -64.0f; x < 64.0f; x += 8.0f) {
        CHECK(late.heightAt({x, 3.0f}) == later.heightAt({x, 3.0f}));
        CHECK(late.heightAt({x, 3.0f}) == early.heightAt({x, 3.0f}));
    }
}

TEST("waves rise with the wind, settle in shallow water, and move each water by its share") {
    WaveSettings light, strong, shallow;
    light.shape.windSpeed   = 4.0f;
    strong.shape.windSpeed  = 12.0f;
    shallow.shape.windSpeed = 12.0f;
    shallow.shape.depth     = 3.0f;

    const float gentle = seaRoughness(light);
    const float rough  = seaRoughness(strong);
    CHECK(gentle > 0.0f);
    CHECK(rough > 2.0f * gentle);
    CHECK(seaRoughness(shallow) < 0.8f * rough);
    // A sheltered harbor has half the sea's waves, and a pond has none.
    const float half = seaRoughness(strong, 0.5f);
    CHECK(half > 0.3f * rough);
    CHECK(half < 0.7f * rough);
    CHECK(seaRoughness(strong, 0.0f) == 0.0f);
}

TEST("a scene with no water builds no waves, and the last water to go takes its waves along") {
    World frame;
    WaterSystem system;
    frame.scene.environment().waves.shape.windSpeed = 12.0f;
    const auto still = [&] {
        const WaterData& water = frame.scene.state<WaterData>();
        return water.bodies().empty() && !water.waves().surface.swell && water.waves().surface.time == 0.0
            && water.waves().detailDrift == glm::vec2(0.0f);
    };

    frame.tick(system, 30);
    system.update(frame);
    CHECK(still());

    const EntityId ocean = addWater(frame.scene, frame.resources, glm::vec3(0.0f), {40.0f, 40.0f}, sea());
    frame.tick(system);
    CHECK(frame.scene.state<WaterData>().waves().surface.swell != nullptr);
    CHECK(frame.scene.state<WaterData>().waves().surface.time > 0.0);

    frame.scene.destroyEntity(ocean);
    frame.tick(system);
    CHECK(still());
}

TEST("a surge raises a ridge where gameplay asks, on the water that takes waves, and is not saved") {
    World frame;
    WaterSystem system;
    Scene& scene = frame.scene;
    WaveSettings& waves = scene.environment().waves;
    WaveSurge& surge = waves.surges[0];
    waves.shape.windSpeed = 0.0f;
    surge.center          = {0.0f, 0.0f};
    surge.direction       = {1.0f, 0.0f};
    surge.height          = 2.0f;
    surge.halfWidth       = 3.0f;
    surge.halfLength      = 10.0f;
    addWater(scene, frame.resources, glm::vec3(0.0f), {100.0f, 100.0f}, sea(), 1.0f);
    // On a roof above the crest, with no share of the waves.
    addWater(scene, frame.resources, {0.0f, 20.0f, 0.0f}, {8.0f, 8.0f}, pond(1.0f), 1.0f);
    system.update(frame);
    const WaterData& water = scene.state<WaterData>();

    CHECK_NEAR(water.at({0.0f, 5.0f, 0.0f}).surface, 2.0f, 0.05f);
    CHECK_NEAR(water.at({10.0f, 5.0f, 0.0f}).surface, 0.0f, 0.05f);
    CHECK_NEAR(water.at({0.0f, 5.0f, 30.0f}).surface, 0.0f, 0.05f);
    CHECK_NEAR(water.at({0.0f, 20.5f, 0.0f}).surface, 20.0f, 1e-4f);
    CHECK_NEAR(water.waves().surface.heightAt({0.0f, 0.0f}), 2.0f, 0.05f);

    const std::string saved = SceneSerializer::saveToString(scene, frame.resources);
    World loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded.scene, loaded.resources));
    CHECK(loaded.scene.environment().waves.surges[0].height == 0.0f);
}

TEST("a pond freezes over before a lake with waves does, its water stands still as it closes, and the open sea never freezes") {
    World frame;
    Scene& scene = frame.scene;
    WaterSystem system;
    Water choppy = pond(6.0f);
    choppy.waves = 0.5f;
    addWater(scene, frame.resources, glm::vec3(0.0f), {20.0f, 20.0f}, pond(6.0f, 2.0f));
    addWater(scene, frame.resources, {50.0f, 0.0f, 0.0f}, {20.0f, 20.0f}, choppy);
    addWater(scene, frame.resources, {100.0f, 0.0f, 0.0f}, {20.0f, 20.0f}, sea());
    const auto frozenAt = [&](float ice) {
        scene.state<WeatherData>().ground.ice = ice;
        system.update(frame);
        const WaterData& water = scene.state<WaterData>();
        return glm::vec3(water.at({0.0f, -1.0f, 0.0f}).frozen, water.at({50.0f, -3.0f, 0.0f}).frozen, water.at({100.0f, -3.0f, 0.0f}).frozen);
    };
    const auto runs = [&] { return glm::length(scene.state<WaterData>().at({0.0f, -1.0f, 0.0f}).flow); };
    CHECK(frozenAt(0.0f) == glm::vec3(0.0f));
    CHECK_NEAR(runs(), 2.0f, 1e-4f);
    CHECK_NEAR(frozenAt(0.25f), glm::vec3(0.25f, 0.0f, 0.0f), 1e-5f);
    CHECK_NEAR(runs(), 1.0f, 1e-4f);
    CHECK_NEAR(frozenAt(0.75f), glm::vec3(0.75f, 0.5f, 0.0f), 1e-5f);
    CHECK(runs() == 0.0f);
    CHECK(frozenAt(1.0f) == glm::vec3(1.0f, 1.0f, 0.0f));
    CHECK(scene.state<WaterData>().at({50.0f, -1.0f, 0.0f}).surface == 0.0f);
}

TEST("ice on a water with a collider carries what comes onto it and bears up what floated, a light board too, but not what had sunk, and lets both down when it thaws") {
    Game game;
    Scene& scene = game.scene();
    WeatherSettings& weather = scene.environment().weather;
    weather.changeSeconds = 0.0f;
    const EntityId lake = addWater(scene, game.resources(), glm::vec3(0.0f), {40.0f, 40.0f}, pond(6.0f));
    Rigidbody still;
    still.motion = Physics::Motion::Static;
    scene.add(lake, still);
    Collider surface;
    surface.parts.clear();
    REQUIRE(addMeshCollider(game.resources(), surface, scene.get<Mesh>(lake).mesh) > 0u);
    scene.add(lake, surface);
    addFloor(scene, -6.0f);
    // A heavy one, whose middle floats under the surface.
    Buoyancy low;
    low.buoyancy = 1.3f;
    const float afloat  = restingAt(0.0f, 0.5f, low);
    const EntityId raft = addCrate(scene, {0.0f, afloat, 0.0f});
    scene.add(raft, low);
    Buoyancy light;
    light.buoyancy = 5.0f;
    const EntityId board = addBody(scene, {-5.0f, 0.0f, 5.0f}, box({0.5f, 0.02f, 0.5f}), Physics::Motion::Dynamic);
    scene.add(board, light);
    Buoyancy heavy;
    heavy.buoyancy = 0.5f;
    const EntityId chest = addCrate(scene, {-5.0f, -5.5f, -5.0f});
    scene.add(chest, heavy);
    const auto heightOf = [&](EntityId id) { return scene.get<Transform>(id).position.y; };
    const auto hitsIce  = [&] { return raycast(scene, {10.0f, 3.0f, 10.0f}, {0.0f, -1.0f, 0.0f}, 4.0f).has_value(); };

    // Frames of 8 ticks, 0.13 s each: it closes after about 85 s in the cold, bears the raft up on the way, and is open again 45 s after it is over.
    EntityId crate;
    float highest = 0.0f;
    game.run(1800, [&](int frame) {
        highest = std::max(highest, heightOf(board));
        if (frame == 10) {
            CHECK(!hitsIce());
            CHECK_NEAR(heightOf(raft), afloat, 0.05f);
            weather.ice = 1.0f;
        } else if (frame == 900) {
            CHECK(hitsIce());
            CHECK_NEAR(heightOf(raft), 0.5f, 0.02f);
            CHECK_NEAR(heightOf(board), 0.02f, 0.02f);
            CHECK(heightOf(chest) < -5.0f);
            crate = addCrate(scene, {5.0f, 1.0f, 5.0f});
        } else if (frame == 930) {
            CHECK_NEAR(heightOf(crate), 0.5f, 0.02f);
            weather.ice = 0.0f;
        }
    }, 8);
    CHECK(!hitsIce());
    CHECK(heightOf(crate) < -3.0f);
    CHECK_NEAR(heightOf(raft), afloat, 0.05f);
    CHECK(highest < 0.1f);
}

TEST("a crate that carries a tank of water collides in any weather, as its collider is its own and no ice") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene, 0.0f);
    const EntityId tank = addCrate(scene, {0.0f, 1.0f, 0.0f});
    scene.add(tank, pond(0.5f));
    game.run(60);
    CHECK_NEAR(scene.get<Transform>(tank).position.y, 0.5f, 0.02f);
}

TEST("a floating body that is tipped over turns back to lie flat, and soon stops rocking") {
    // Each face pulls by the cube of how far it faces up, times its area over the largest face's. So two faces pull alike where the square of the tip's tangent is the upper face's area over the other's: at 40 degrees for a body 1 x 1.4 x 1 tipped off its top, at 66 for a raft 2 x 0.2 x 1 tipped over its long side.
    struct Tip {
        const char* name;
        glm::vec3   half;
        glm::vec3   axis;
        float       radians;
        Buoyancy    buoyant;
        float       past;  // The most it rocks past flat, a share of its tip.
    };
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::vec3 alongX(1.0f, 0.0f, 0.0f);
    const glm::vec3 alongZ(0.0f, 0.0f, 1.0f);
    // The water calms rocking at half of critical damping or more, and a spring calmed that much swings past its rest by at most e^(-pi / sqrt(3)) of where it started, under a sixth. The pull of a tip near the balance is no spring's.
    const Tip tips[] = {
        {"a cube",                  glm::vec3(0.5f),    alongZ, 0.3f,                Buoyancy{},    1.0f / 6.0f},
        {"a cube slow to right",    glm::vec3(0.5f),    alongZ, 0.3f,                SLOW_RIGHTING, 1.0f / 6.0f},
        {"a tall body",             {0.5f, 0.7f, 0.5f}, alongZ, glm::radians(30.0f), Buoyancy{},    1.0f},
        {"a raft on its long side", {1.0f, 0.1f, 0.5f}, alongX, glm::radians(60.0f), Buoyancy{},    1.0f},
    };
    for (const Tip& tip : tips) {
        Game game;
        Scene& scene = game.scene();
        addWater(scene, game.resources(), glm::vec3(0.0f), {40.0f, 40.0f}, pond(6.0f));
        const glm::vec3 rest(0.0f, restingAt(0.0f, tip.half.y, tip.buoyant), 0.0f);
        const glm::quat tipped = glm::angleAxis(tip.radians, tip.axis);
        const EntityId body    = addBody(scene, rest, box(tip.half), Physics::Motion::Dynamic, tipped);
        scene.add(body, tip.buoyant);

        float past = 0.0f;
        game.run(900, [&](int) {
            const glm::vec3 top = scene.get<Transform>(body).rotation * up;
            past = std::max(past, -std::atan2(glm::dot(glm::cross(up, top), tip.axis), top.y));
        });
        std::printf("%s\n", tip.name);
        CHECK(past < tip.past * tip.radians);
        CHECK(leanFrom(scene.get<Transform>(body).rotation, up) < glm::radians(1.0f));
    }
}

TEST("a tall floating body rides waves upright for a minute, leaning no more than the steepest water under it") {
    // Narrower on top than on its sides, it keeps its top up as it was set down, and leans with the water, not over.
    const glm::vec3 half(0.5f, 0.7f, 0.5f);
    Game game;
    Scene& scene = game.scene();
    scene.environment().waves.shape.windSpeed = 8.0f;
    addWater(scene, game.resources(), glm::vec3(0.0f), {60.0f, 60.0f}, sea(), 1.0f);
    const EntityId post = addBody(scene, {0.0f, restingAt(0.0f, half.y, Buoyancy{}), 0.0f}, box(half));
    scene.add(post, Buoyancy{});
    float lean  = 0.0f;
    float slope = 0.0f;
    game.run(60 * 60, [&](int) {
        const Transform& pose = scene.get<Transform>(post);
        const glm::vec3 water = scene.state<WaterData>().at(pose.position).normal;
        lean  = std::max(lean, leanFrom(pose.rotation, glm::vec3(0.0f, 1.0f, 0.0f)));
        slope = std::max(slope, leanFrom(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), water));
    });
    CHECK(lean < slope);
}

TEST("a hull on waves as long as it is, or as wide, rises by their mean and lies level, as if no corner rode a crest alone") {
    // A crest under each end and still water under the middle: under the whole hull the water lies half a crest up, so the hull rests half a crest higher than on calm water.
    constexpr float CREST = 0.4f;
    const glm::vec3 half(4.0f, 0.25f, 1.0f);
    const auto rest = [&](const glm::vec2& along, float crest) {
        Game game;
        Scene& scene = game.scene();
        WaveSettings& waves = scene.environment().waves;
        waves.shape.windSpeed = 0.0f;
        const float apart = 2.0f * (along.x > 0.0f ? half.x : half.z);
        for (const float end : {-0.5f, 0.5f}) {
            WaveSurge& surge = waves.surges[end < 0.0f ? 0 : 1];
            surge.center     = along * (end * apart);
            surge.direction  = along;
            surge.height     = crest;
            surge.halfWidth  = 0.5f * apart;
            surge.halfLength = 50.0f;
        }
        addWater(scene, game.resources(), glm::vec3(0.0f), {60.0f, 60.0f}, sea(), 1.0f);
        const EntityId hull = addBody(scene, {0.0f, restingAt(0.0f, half.y, Buoyancy{}), 0.0f}, box(half));
        scene.add(hull, Buoyancy{});
        game.run(600);
        return scene.get<Transform>(hull);
    };
    const float calm = rest(glm::vec2(1.0f, 0.0f), 0.0f).position.y;
    for (const glm::vec2 along : {glm::vec2(1.0f, 0.0f), glm::vec2(0.0f, 1.0f)}) {
        const Transform pose = rest(along, CREST);
        CHECK_NEAR(pose.position.y - calm, 0.5f * CREST, 1e-3f);
        CHECK(leanFrom(pose.rotation, glm::vec3(0.0f, 1.0f, 0.0f)) < glm::radians(0.05f));
    }
}

TEST("floating comes out the same to the bit whether the water system saw the tick before or starts afresh, as in a replay") {
    // A system that starts afresh draws the waves of the tick before for itself; one that ran keeps them from that tick.
    const auto ride = [](bool afresh) {
        World frame;
        frame.scene.environment().waves.shape.windSpeed = 12.0f;
        addWater(frame.scene, frame.resources, glm::vec3(0.0f), {60.0f, 60.0f}, sea(), 1.0f);
        const glm::quat leaning = glm::angleAxis(0.2f, glm::normalize(glm::vec3(1.0f, 0.0f, 1.0f)));
        const EntityId raft     = addBody(frame.scene, glm::vec3(0.0f), box({1.0f, 0.2f, 0.6f}), Physics::Motion::Dynamic, leaning);
        frame.scene.add(raft, Buoyancy{});
        WaterSystem first;
        frame.tick(first, 30);
        WaterSystem second;
        WaterSystem& now = afresh ? second : first;
        std::vector<glm::vec3> speeds;
        for (int i = 0; i < 30; ++i) {
            frame.tick(now);
            speeds.push_back(frame.scene.get<Rigidbody>(raft).linearVelocity);
            speeds.push_back(frame.scene.get<Rigidbody>(raft).angularVelocity);
        }
        return speeds;
    };
    CHECK(ride(false) == ride(true));
}

TEST("a buoyant body floats at its waterline and drifts with the water's flow") {
    Game game;
    Scene& scene = game.scene();
    // A river, 6 m deep, that runs at 2 m/s.
    const EntityId river = addWater(
        scene,
        game.resources(),
        glm::vec3(0.0f),
        {80.0f, 20.0f},
        pond(6.0f, 2.0f)
    );
    const EntityId raft  = addCrate(scene, {-30.0f, 2.0f, 0.0f});
    const EntityId stone = addCrate(scene, {-30.0f, 2.0f, 5.0f});
    scene.add(raft, Buoyancy{});

    float settled = 0.0f;
    game.run(300, [&](int frame) { if (frame == 270) settled = scene.get<Transform>(raft).position.y; });

    // Wholly under water, the raft is lifted by 2.2 times gravity. So it rests with 1/2.2 of its height under water, and its middle 0.045 m above the surface.
    const glm::vec3 at = scene.get<Transform>(raft).position;
    CHECK_NEAR(at.y, 0.5f - 1.0f / 2.2f, 0.05f);
    // Judged by its height, because at the end of a tick the vertical velocity still holds gravity's pull of that tick.
    CHECK(std::fabs(at.y - settled) < 1e-3f);
    const glm::vec3 flow = scene.state<WaterData>().at(at).flow;
    CHECK(scene.state<WaterData>().at(at).body == river);
    CHECK_NEAR(
        glm::vec2(scene.get<Rigidbody>(raft).linearVelocity.x, scene.get<Rigidbody>(raft).linearVelocity.z),
        glm::vec2(flow.x, flow.z),
        0.2f
    );
    CHECK(glm::length(glm::vec2(at.x, at.z) - glm::vec2(-30.0f, 0.0f)) > 5.0f);
    CHECK(scene.get<Transform>(stone).position.y < -6.0f);
}

TEST("a floating body under a parent scaled to zero or nearly so keeps the speed it had, however deep in the water the parent is") {
    for (const float least : {0.0f, 1e-4f}) {
        Game game;
        Scene& scene = game.scene();
        addWater(scene, game.resources(), glm::vec3(0.0f), {40.0f, 40.0f}, pond(6.0f));
        const float depth     = 3.0f;
        const EntityId parent = scene.createEntity();
        Transform sunk;
        sunk.position.y = -depth;
        scene.add(parent, sunk);
        const EntityId raft = addCrate(scene, {0.0f, depth + restingAt(0.0f, 0.5f, Buoyancy{}), 0.0f});
        scene.add(raft, Buoyancy{});
        HierarchyOperations::setParent(scene, raft, parent);

        glm::vec3 speed(0.0f);
        game.run(60, [&](int frame) {
            if (frame != 30) return;
            speed = scene.get<Rigidbody>(raft).linearVelocity;
            scene.get<Transform>(parent).scale = glm::vec3(least);
        });
        CHECK(scene.get<Rigidbody>(raft).linearVelocity == speed);
    }
}
