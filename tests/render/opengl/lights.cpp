// Which lights reach what is drawn, and which shadows are cast: the key sun's cascades and every caster of a spot.

#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/hidden.h"
#include "storage/light/gl_shadow_atlas.h"
#include "system/render/render_limits.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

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
    scene.add(stain, Decal{}).material = plaster;
    low.position = {1.5f, 1.0f, 0.0f};
    const EntityId smoke = scene.createEntity();
    scene.add(smoke, low);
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
    scene.add(smoke, puff);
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
