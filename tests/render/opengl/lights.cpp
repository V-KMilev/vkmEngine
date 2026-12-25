// Which lights and probes reach what is drawn, and which shadows are cast: the key sun's cascades and every caster of a spot.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_opengl/core/gl.h"

#include "convention/gl_bindings.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/settings/environment.h"
#include "storage/light/gl_cluster_grid.h"
#include "storage/light/gl_shadow_atlas.h"
#include "system/render/render_limits.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// One white puff that stays as it is.
ParticleEmitter stillPuff() {
    ParticleEmitter puff;
    puff.blend        = ParticleBlend::Alpha;
    puff.rate         = 0.0f;
    puff.burst        = 1;
    puff.lifetime     = {1000.0f, 1000.0f};
    puff.speed        = {0.0f, 0.0f};
    puff.acceleration = glm::vec3(0.0f);
    puff.size         = {1.0f, 1.0f};
    puff.color.keys   = {{0.0f, glm::vec4(1.0f)}};
    puff.sizeOverLife.keys.clear();
    return puff;
}

// Turns the sky off and the fog on, so that the scene's lamps alone light it. Returns the fog's settings.
FogSettings& darkFog(Scene& scene) {
    scene.environment().sky.intensity = 0.0f;
    scene.environment().fog.enabled   = true;
    return scene.environment().fog;
}

// A spot at @p at that shines straight up, its cone of @p outer degrees full inside @p inner.
EntityId addBeam(Scene& scene, const glm::vec3& at, float inner, float outer, float intensity, float radius) {
    const EntityId spot = addLamp(scene, at, glm::vec3(1.0f), intensity, radius);
    scene.get<Transform>(spot).rotation = glm::quatLookAt(glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    Light& beam = scene.get<Light>(spot);
    beam.type           = LightType::Spot;
    beam.innerConeAngle = glm::radians(inner);
    beam.outerConeAngle = glm::radians(outer);
    return spot;
}

// Calls @p move with 1/8, 2/8 and on to 1, and returns the least share that the fog's glow round @p at keeps of its brightest so far.
float leastKept(Screen& screen, const glm::vec2& at, const std::function<void(float)>& move) {
    constexpr int STEPS = 8;
    std::vector<std::function<void()>> steps;
    for (int i = 1; i <= STEPS; ++i) {
        steps.push_back([&move, i] { move(float(i) / STEPS); });
    }
    float most  = 1.0f;
    float least = 1.0f;
    for (const Picture& frame : screen.shots(steps)) {
        const float glow = luminance(frame.mean(Rect::around(at, 4)));
        std::printf("  %.1f", glow);
        most  = std::max(most, glow);
        least = std::min(least, glow / most);
    }
    std::printf("\n");
    return least;
}

std::optional<uint32_t> g_heldProbes;  ///< Every cluster's probe bits in place of the cull's; none leaves the cull's.

// Under a DrawHook: puts g_heldProbes in the grid before the first draw or dispatch after the cull.
void holdProbes() {
    static bool culled = false;
    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    if (!std::exchange(culled, labelOf(static_cast<GLuint>(program)) == "cluster") || !g_heldProbes) return;
    GLint grid = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, GLBindings::SSBOBindingPoints::CLUSTER_GRID, &grid);
    constexpr size_t   WORDS = GLClusterGrid::CLUSTER_STRIDE / sizeof(uint32_t);
    constexpr GLintptr BYTES = GLClusterGrid::NUM_CLUSTERS * GLClusterGrid::CLUSTER_STRIDE;
    std::vector<uint32_t> clusters(GLClusterGrid::NUM_CLUSTERS * WORDS);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetNamedBufferSubData(static_cast<GLuint>(grid), 0, BYTES, clusters.data());
    for (size_t probes = GLClusterGrid::LIGHT_WORDS; probes < clusters.size(); probes += WORDS) clusters[probes] = *g_heldProbes;
    // The grid takes no write from the CPU, so through a buffer that does.
    GLuint held = 0;
    glCreateBuffers(1, &held);
    glNamedBufferStorage(held, BYTES, clusters.data(), 0);
    glCopyNamedBufferSubData(held, static_cast<GLuint>(grid), 0, 0, BYTES);
    glDeleteBuffers(1, &held);
}

} // namespace

TEST("of two suns, the one the scene keys casts the cascades, and the other lights without them") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.3f), 0.9f));
    place(
        scene,
        shapes.cube,
        material(screen.resources(), "test:post", glm::vec3(0.3f)),
        {0.0f, 1.0f, 0.0f},
        {0.4f, 2.0f, 0.4f}
    );
    // The key, which the sky aims from the east, casts west; the second, from the west, would cast east.
    scene.environment().sky.sunAzimuth   = 90.0f;
    scene.environment().sky.sunElevation = 35.0f;
    addSun(scene);
    const EntityId other = scene.createEntity();
    Transform otherPose;
    otherPose.rotation = glm::quatLookAt(
        glm::normalize(glm::vec3(1.0f, -0.7f, 0.0f)),
        glm::vec3(0.0f, 1.0f, 0.0f)
    );
    scene.add(other, otherPose);
    Light second;
    second.intensity = 1.0f;
    second.shadows   = LightShadows::Live;
    scene.add(other, second);
    const EntityId eye = addEye(scene, {0.0f, 4.0f, 7.0f}, {0.0f, 0.0f, 0.0f});

    const Picture frame = screen.shot();

    const glm::vec3 west = frame.mean(Rect::around(pixelOf(scene, eye, {-1.4f, 0.0f, 0.0f}), 3));
    const glm::vec3 east = frame.mean(Rect::around(pixelOf(scene, eye, {1.4f, 0.0f, 0.0f}), 3));
    const glm::vec3 open = frame.mean(Rect::around(pixelOf(scene, eye, {0.0f, 0.0f, 2.0f}), 3));
    std::printf("  west %.0f, east %.0f, open %.0f\n", luminance(west), luminance(east), luminance(open));
    CHECK(luminance(west) < 0.8f * luminance(open));
    CHECK(luminance(east) > 0.9f * luminance(open));
    // The second casts no shadow by rule, not for want of room.
    CHECK(countInLog("found no free atlas tile") == 0);
}

TEST("more shadowed lamps than a frame has cubes for are named once in the log, though one goes and comes back") {
    Screen screen;
    Scene& scene = screen.scene();
    EntityId lamp;
    for (uint32_t i = 0; i <= MAX_SHADOW_CASTERS_CUBE; ++i) {
        lamp = addLamp(scene, {float(i), 1.0f, 0.0f}, glm::vec3(1.0f), 5.0f, 5.0f);
        scene.get<Light>(lamp).shadows = LightShadows::Live;
    }
    addEye(scene, {0.0f, 1.0f, 5.0f}, {0.0f, 1.0f, 0.0f});
    screen.shots({[&] { setHidden(scene, lamp, true); }, [&] { setHidden(scene, lamp, false); }});
    CHECK(countInLog("found no free atlas tile") == 1);
}

TEST("the floor, a decal, smoke and the fog take a lamp alike wherever it stands among the most lights a frame holds") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle plaster = material(screen.resources(), "test:floor", glm::vec3(0.5f));
    scene.environment().sky.sunElevation = -30.0f;
    scene.environment().fog.enabled      = true;
    addFloor(scene, shapes, plaster);
    Transform low;
    low.position = {-1.5f, 0.0f, 0.0f};
    low.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    const EntityId stain = scene.createEntity();
    scene.add(stain, low);
    Decal decal;
    decal.material = plaster;
    decal.landsOn  = LandsOn::All;
    scene.add(stain, decal);
    low.position = {1.5f, 1.0f, 0.0f};
    const EntityId smoke = scene.createEntity();
    scene.add(smoke, low);
    scene.add(smoke, stillPuff());
    // One lit; the rest black and behind the eye, in no cluster, so no other lamp's bit stands in for its own.
    const glm::vec3 lit(0.0f, 2.0f, 0.0f);
    const glm::vec3 behind(0.0f, 2.0f, 40.0f);
    std::vector<EntityId> lamps;
    for (uint32_t i = 0; i < Config::MAX_LIGHTS; ++i) {
        lamps.push_back(addLamp(scene, behind, glm::vec3(0.0f), 20.0f, 10.0f));
    }
    addEye(scene, {0.0f, 3.0f, 5.0f}, {0.0f, 0.5f, 0.0f});
    const auto only = [&](size_t lamp) {
        return [&scene, &lamps, lamp, lit, behind] {
            for (size_t i = 0; i < lamps.size(); ++i) {
                scene.get<Light>(lamps[i]).color        = glm::vec3(i == lamp ? 1.0f : 0.0f);
                scene.get<Transform>(lamps[i]).position = i == lamp ? lit : behind;
            }
        };
    };

    // Lamps at the ends of the 32-bit words of a cluster's bits.
    const std::vector<Picture> frames = screen.shots({only(0), only(31), only(32), only(lamps.size() - 1)});

    REQUIRE(frames.size() == 5u);
    CHECK(differing(frames[0], frames[1]) > 0.5f);
    for (size_t i = 2; i < frames.size(); ++i) CHECK(differing(frames[1], frames[i], 0) == 0.0f);
}

TEST("a lamp inside a puff of smoke lights it alike wherever it is in there, so no puff flares as it drifts past a lamp") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().sky.sunElevation = -30.0f;
    const glm::vec3 middle(0.0f, 1.0f, 0.0f);
    Transform at;
    at.position = middle;
    const EntityId smoke = scene.createEntity();
    scene.add(smoke, at);
    scene.add(smoke, stillPuff());
    const EntityId lamp = addLamp(scene, middle, glm::vec3(1.0f), 0.2f, 10.0f);
    const EntityId eye  = addEye(scene, {0.0f, 1.0f, 5.0f}, middle);
    // Toward the eye, so that the same side is lit.
    const auto from = [&](float meters) {
        return [&scene, lamp, middle, meters] {
            scene.get<Transform>(lamp).position = middle + glm::vec3(0.0f, 0.0f, meters);
        };
    };

    const std::vector<Picture> frames = screen.shots({from(0.5f), from(0.001f)});

    const Rect puff = Rect::around(pixelOf(scene, eye, middle), 10);
    std::printf("  half a radius off %.0f, at its middle %.0f\n", luminance(frames[1].mean(puff)), luminance(frames[2].mean(puff)));
    CHECK(luminance(frames[1].mean(puff)) > 20.0f);
    CHECK(differing(frames[1], frames[2]) == 0.0f);
}

TEST("the fog's glow round a lamp only grows as the lamp comes nearer by one of the fog's cells, so it never flashes") {
    Screen screen;
    Scene& scene = screen.scene();
    const FogSettings& fog = darkFog(scene);
    const EntityId eye = addEye(scene, glm::vec3(0.0f), {0.0f, 0.0f, -1.0f});
    const Camera lens = scene.get<Camera>(eye);
    // On the ray of a cell's middle, @p slice slices deep.
    const auto deep = [&](float slice) {
        const float depth  = lens.zNear * std::pow(fog.maxDistance / lens.zNear, slice / FogSettings::FROXELS_Z);
        const float across = std::tan(0.5f * lens.fovY) * depth / FogSettings::FROXELS_Y;
        return glm::vec3(across, across, -depth);
    };
    // From the middle of a cell to that of the next.
    const EntityId lamp = addLamp(scene, deep(31.5f), glm::vec3(1.0f), 1.0f, 5.0f);
    const auto come     = [&](float way) { scene.get<Transform>(lamp).position = deep(31.5f - way); };

    CHECK(leastKept(screen, pixelOf(scene, eye, deep(31.5f)), come) > 0.95f);
}

TEST("a lamp of a short reach glows in the fog however far off it is") {
    Screen screen;
    Scene& scene = screen.scene();
    darkFog(scene);
    const EntityId eye = addEye(scene, glm::vec3(0.0f), {0.0f, 0.0f, -1.0f});
    // Between four of the fog's cells, farther from the middle of each than it reaches.
    const EntityId lamp = addLamp(scene, {0.0f, 0.0f, -95.0f}, glm::vec3(1.0f), 10000.0f, 1.0f);
    const auto come     = [&](float way) { scene.get<Transform>(lamp).position.z = 4.0f * way - 95.0f; };

    CHECK(leastKept(screen, pixelOf(scene, eye, {0.0f, 0.0f, -95.0f}), come) > 0.95f);
}

TEST("a spot's narrow beam seen from the side only grows brighter in the fog as the eye nears it") {
    Screen screen;
    Scene& scene = screen.scene();
    darkFog(scene);
    addBeam(scene, {0.0f, -3.0f, 0.0f}, 5.0f, 7.5f, 1500.0f, 10.0f);
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 6.0f}, glm::vec3(0.0f));
    const auto come    = [&](float way) { scene.get<Transform>(eye).position.z = 6.0f - 1.2f * way; };

    CHECK(leastKept(screen, pixelOf(scene, eye, glm::vec3(0.0f)), come) > 0.95f);
}

TEST("the fog behind a board that blocks a spot's narrow beam stays dark wherever the eye stands") {
    Screen screen;
    Scene& scene = screen.scene();
    darkFog(scene);
    const EntityId spot = addBeam(scene, {0.0f, -5.0f, 0.0f}, 10.0f, 15.0f, 5000.0f, 20.0f);
    scene.get<Light>(spot).shadows = LightShadows::Live;
    const MaterialHandle black = material(screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f);
    place(scene, Shapes(screen.resources()).cube, black, {0.0f, -2.0f, 0.0f}, {6.0f, 0.1f, 6.0f});
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 20.0f}, glm::vec3(0.0f));
    std::vector<std::function<void()>> nearer;
    for (int i = 1; i <= 8; ++i) {
        nearer.push_back([&, i] { scene.get<Transform>(eye).position.z = 20.0f - 0.4f * float(i); });
    }

    for (const Picture& frame : screen.shots(nearer)) {
        const auto glow = [&](float height) {
            return luminance(frame.mean(Rect::around(pixelOf(scene, eye, {0.0f, height, 0.0f}), 4)));
        };
        CHECK(glow(-3.0f) > 100.0f);
        CHECK(glow(0.0f) < 1.0f);
    }
}

TEST("a shaft of sunlight thinner than the fog's cells are deep holds as the eye nears it") {
    Screen screen;
    Scene& scene = screen.scene();
    scene.environment().fog.enabled        = true;
    scene.environment().sky.intensity      = 0.05f;
    scene.environment().sky.lightIntensity = 20.0f;
    scene.environment().sky.sunAzimuth     = 90.0f;
    scene.environment().sky.sunElevation   = 20.0f;
    addSun(scene);
    // Through a slit a meter wide between two walls to the east, before a black wall.
    const MeshHandle cube = Shapes(screen.resources()).cube;
    const MaterialHandle black = material(screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f);
    for (const float side : {-1.0f, 1.0f}) {
        place(scene, cube, black, {8.0f, 0.0f, 20.5f * side}, {0.2f, 60.0f, 40.0f});
    }
    place(scene, cube, black, {0.0f, 0.0f, -10.0f}, {60.0f, 60.0f, 0.2f});
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 12.0f}, glm::vec3(0.0f));
    const auto come    = [&](float way) { scene.get<Transform>(eye).position.z = 12.0f - 1.8f * way; };

    CHECK(leastKept(screen, pixelOf(scene, eye, glm::vec3(0.0f)), come) > 0.6f);
}

TEST("a lamp close to a wall glows in the fog wherever the eye stands, though the middle of the fog's cell that holds it may lie in the wall") {
    Screen screen;
    Scene& scene = screen.scene();
    // Scattered alike toward every side, so that the light right beside the lamp counts for much.
    darkFog(scene).anisotropy = 0.0f;
    // Black at every angle, so that the picture holds the fog's light alone.
    const MaterialHandle black = material(screen.resources(), "test:black", glm::vec3(0.0f), 1.0f, 1.0f);
    place(scene, Shapes(screen.resources()).cube, black, {0.0f, 0.0f, -0.65f}, {8.0f, 8.0f, 1.0f});
    const EntityId lamp = addLamp(scene, glm::vec3(0.0f), glm::vec3(1.0f), 5.0f, 5.0f);
    scene.get<Light>(lamp).shadows = LightShadows::Live;
    const EntityId eye = addEye(scene, {0.0f, 0.0f, 8.4f}, glm::vec3(0.0f));
    const auto come    = [&](float way) { scene.get<Transform>(eye).position.z = 8.4f - 1.6f * way; };

    CHECK(leastKept(screen, pixelOf(scene, eye, glm::vec3(0.0f)), come) > 0.5f);
}

TEST("two probes whose blends overlap light a floor, chrome, glass, smoke and a held ball as they do with every probe tested at every pixel, however the eye stands") {
    // No sun, and a blue sky; the probes see the panels above them, one red, one green.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f), 1.0f));
    const MaterialHandle chrome = material(r, "test:chrome", glm::vec3(0.95f), 0.05f, 1.0f);
    place(scene, shapes.sphere, chrome, {-1.0f, 0.5f, 0.8f});
    // Drawn over the rest, through a narrower view, but lit where it is.
    const EntityId held = place(scene, shapes.sphere, chrome, {0.6f, 0.4f, 0.4f}, glm::vec3(0.4f));
    scene.get<Mesh>(held).seenBy = SeenBy::Viewmodel;
    MaterialAsset glass;
    glass.type      = MaterialType::Transparent;
    glass.albedo    = {0.9f, 0.95f, 1.0f, 0.3f};
    glass.roughness = 0.05f;
    place(scene, shapes.cube, r.add(std::move(glass), "test:glass"), {1.0f, 0.6f, -0.5f}, {1.5f, 0.05f, 1.0f});
    const EntityId smoke = scene.createEntity();
    Transform low;
    low.position = {0.2f, 0.6f, 1.0f};
    scene.add(smoke, low);
    scene.add(smoke, stillPuff());
    // Each blends into the other, and into the sky, over half its box: over many clusters.
    const glm::vec3 half(2.5f, 0.6f, 1.5f);
    for (const float side : {-1.0f, 1.0f}) {
        const glm::vec3 at(side * 1.5f, 0.5f, side * 0.4f);
        MaterialAsset glow;
        glow.albedo   = {0.0f, 0.0f, 0.0f, 1.0f};
        glow.emission = side < 0.0f ? glm::vec3(4.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 4.0f, 0.0f);
        const char* name = side < 0.0f ? "test:red glow" : "test:green glow";
        place(scene, shapes.cube, r.add(std::move(glow), name), {side * 4.0f, 4.0f, 0.0f}, {8.0f, 0.2f, 16.0f});
        const EntityId probe = scene.createEntity();
        Transform center;
        center.position = at;
        scene.add(probe, center);
        ReflectionProbe captured;
        captured.halfExtents = half;
        captured.falloff     = 0.5f;
        scene.add(probe, captured);
    }

    // Far, near and low, rolled, and in the boxes.
    struct Pose { glm::vec3 eye, up; };
    const Pose poses[] = {
        {{0.0f, 3.4f, 4.5f}, {0.0f, 1.0f, 0.0f}},
        {{-7.0f, 1.0f, -6.0f}, {0.0f, 1.0f, 0.0f}},
        {{2.0f, 3.5f, -2.5f}, {0.6f, 1.0f, -0.8f}},
        {{-1.8f, 0.7f, 1.2f}, {0.0f, 1.0f, 0.0f}},
    };
    const EntityId eye = addEye(scene, poses[0].eye, glm::vec3(0.0f), poses[0].up);
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(40.0f);
    const DrawHook hook{holdProbes};
    g_heldProbes = std::nullopt;
    std::vector<std::function<void()>> steps;
    for (const Pose& pose : poses) {
        steps.push_back([&] {
            Transform& at = scene.get<Transform>(eye);
            at.position  = pose.eye;
            at.rotation  = glm::quatLookAt(glm::normalize(-pose.eye), pose.up);
            g_heldProbes = std::nullopt;
        });
        steps.push_back([] { g_heldProbes = 0b11u; });
        steps.push_back([] { g_heldProbes = 0u; });
    }
    const std::vector<Picture> frames = screen.shots(steps);

    REQUIRE(frames.size() == 1u + 3u * std::size(poses));
    for (size_t i = 1; i < frames.size(); i += 3) {
        CHECK(differing(frames[i], frames[i + 1], 0) == 0.0f);
        CHECK(differing(frames[i], frames[i + 2]) > 0.01f);
    }
}

TEST("a spot's shadow holds every caster in its cone, and a fixed caster's stays when another moves") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    scene.environment().sky.sunElevation = -30.0f;
    addFloor(scene, shapes, material(screen.resources(), "test:floor", glm::vec3(0.7f), 0.9f));
    // Slabs 2 m up around a spot 4 m up: each one's shadow on the floor twice as far out.
    const MaterialHandle slab = material(screen.resources(), "test:slab", glm::vec3(0.5f));
    const glm::vec2 fixedAt[] = {{-1.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {0.0f, 1.0f}};
    for (const glm::vec2& at : fixedAt) {
        const EntityId id = place(scene, shapes.cube, slab, {at.x, 2.0f, at.y}, {0.3f, 0.05f, 0.3f});
        scene.get<Mesh>(id).movable = false;
    }
    const EntityId mover = place(scene, shapes.cube, slab, {0.7f, 2.0f, 0.7f}, {0.3f, 0.05f, 0.3f});
    const EntityId spot  = scene.createEntity();
    Transform spotPose;
    spotPose.position = {0.0f, 4.0f, 0.0f};
    spotPose.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    scene.add(spot, spotPose);
    Light light = generateLight(LightType::Spot);
    light.intensity      = 80.0f;
    light.radius         = 10.0f;
    light.outerConeAngle = glm::radians(60.0f);
    light.innerConeAngle = glm::radians(50.0f);
    light.shadows        = LightShadows::Baked;
    scene.add(spot, light);
    // From high above, so a slab and its shadow fall apart in the frame.
    const EntityId eye = addEye(scene, {0.0f, 12.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Transform>(mover).position = {-0.7f, 2.0f, -0.7f}; },
    });

    REQUIRE(frames.size() == 2u);
    const auto shade = [&](const Picture& p, glm::vec2 at) {
        return luminance(p.mean(Rect::around(pixelOf(scene, eye, {2.0f * at.x, 0.0f, 2.0f * at.y}), 2)));
    };
    const float lit = luminance(frames[0].mean(Rect::around(pixelOf(scene, eye, {1.4f, 0.0f, -1.4f}), 2)));
    for (const Picture& p : frames) {
        for (const glm::vec2& at : fixedAt) CHECK(shade(p, at) < 0.5f * lit);
    }
    CHECK(shade(frames[0], {0.7f, 0.7f}) < 0.5f * lit);
    CHECK(shade(frames[1], {0.7f, 0.7f}) > 0.8f * lit);
    CHECK(shade(frames[1], {-0.7f, -0.7f}) < 0.5f * lit);
}
