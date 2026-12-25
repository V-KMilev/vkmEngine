// A viewmodel's meshes and particles are drawn through its own field of view, and its parts shade one another alone.

#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/settings/environment.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::pair<glm::vec2, int> centroid(const Picture& picture, bool (*of)(const glm::vec3&)) {
    glm::vec2 sum(0.0f);
    int count = 0;
    for (uint32_t y = 0; y < picture.height; ++y) {
        for (uint32_t x = 0; x < picture.width; ++x) {
            if (!of(picture.at(x, y))) continue;
            sum += glm::vec2(static_cast<float>(x), static_cast<float>(y));
            ++count;
        }
    }
    return {count ? sum / static_cast<float>(count) : glm::vec2(-1.0f), count};
}

// Where a point of a viewmodel lands in the frame, in pixels from the top left.
glm::vec2 heldPixelOf(Scene& scene, EntityId eye, const glm::vec3& at) {
    Camera& lens = scene.get<Camera>(eye);
    const float world = std::exchange(lens.fovY, lens.viewmodelFovY);
    const glm::vec2 pixel = pixelOf(scene, eye, at);
    lens.fovY = world;
    return pixel;
}

EntityId hold(
    Scene& scene,
    MeshHandle mesh,
    MaterialHandle look,
    const glm::vec3& at,
    const glm::vec3& scale
) {
    const EntityId id = place(scene, mesh, look, at, scale);
    scene.get<Mesh>(id).seenBy = SeenBy::Viewmodel;
    return id;
}

} // namespace

TEST("a viewmodel particle is drawn where a viewmodel mesh at its place is, through the viewmodel's field of view") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which both show
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(40.0f);
    // Held 0.6 m ahead, right and low; the viewmodel's 40 degrees put it further from the middle than the world's 70.
    const glm::vec3 held = {0.15f, 1.5f, 4.4f};
    MaterialAsset red;
    red.type   = MaterialType::Unlit;
    red.albedo = {1.0f, 0.0f, 0.0f, 1.0f};
    const EntityId mesh =
        place(scene, shapes.cube, screen.resources().add(std::move(red), "test:red"), held, glm::vec3(0.02f));
    scene.get<Mesh>(mesh).seenBy = SeenBy::Viewmodel;

    const EntityId spark = scene.createEntity();
    Transform at;
    at.position = held;
    scene.add(spark, at);
    ParticleEmitter emitter;
    emitter.emitting     = false;
    emitter.burst        = 1;
    emitter.burstOnStart = false;
    emitter.lifetime     = {100.0f, 100.0f};
    emitter.speed        = {0.0f, 0.0f};
    emitter.acceleration = glm::vec3(0.0f);
    emitter.size         = {0.01f, 0.01f};
    emitter.sizeOverLife.keys.clear();
    emitter.color.keys   = {{0.0f, {0.0f, 1.0f, 0.0f, 1.0f}}};
    emitter.intensity    = 4.0f;
    emitter.seenBy       = SeenBy::Viewmodel;
    scene.add(spark, emitter);

    const std::vector<Picture> frames = screen.shots({
        [&] {
            scene.add(mesh, Hidden{});
            scene.get<ParticleEmitter>(spark).bursting = true;
        },
    });

    REQUIRE(frames.size() == 2u);
    const auto [cube, cubePixels] = centroid(
        frames[0],
        [](const glm::vec3& c) { return c.x > 100.0f && c.y < 60.0f; }
    );
    const auto [dot, dotPixels] = centroid(
        frames[1],
        [](const glm::vec3& c) { return c.y > 100.0f && c.x < 0.5f * c.y && c.z < 0.5f * c.y; }
    );
    const glm::vec2 world = pixelOf(scene, eye, held);
    std::printf(
        "  mesh at (%.1f, %.1f) over %d pixels, particle at (%.1f, %.1f) over %d, the world's lens (%.1f, %.1f)\n",
        cube.x,
        cube.y,
        cubePixels,
        dot.x,
        dot.y,
        dotPixels,
        world.x,
        world.y
    );
    REQUIRE(cubePixels > 0);
    REQUIRE(dotPixels > 0);
    CHECK_NEAR(dot, cube, 1.5f);
    CHECK(glm::length(cube - world) > 5.0f);
}

TEST("a viewmodel stands whole, where it is now, before smoke of its own thick enough to be drawn at half size") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(50.0f);
    MaterialAsset red;
    red.type   = MaterialType::Unlit;
    red.albedo = {1.0f, 0.0f, 0.0f, 1.0f};
    const glm::vec3 left = {-0.1f, 1.6f, 4.5f};
    const EntityId block = hold(scene, shapes.cube, screen.resources().add(std::move(red), "test:red"), left, glm::vec3(0.1f));

    // Each card covers a tenth of the picture, so together they cover it ten times (GLParticlePass::HALF_RESOLUTION_COVER).
    ParticleEmitter thick;
    thick.blend        = ParticleBlend::Alpha;
    thick.emitting     = false;
    thick.burst        = 100;
    thick.shape        = EmitShape::Box;
    thick.halfExtents  = {0.2f, 0.1f, 0.05f};
    thick.lifetime     = {1000.0f, 1000.0f};
    thick.speed        = {0.0f, 0.0f};
    thick.acceleration = glm::vec3(0.0f);
    thick.size         = {0.3f, 0.3f};
    thick.sizeOverLife.keys.clear();
    thick.color.keys   = {{0.0f, {0.6f, 0.6f, 0.65f, 0.25f}}};
    thick.seenBy       = SeenBy::Viewmodel;

    const std::vector<Picture> frames = screen.shots({[&] {
        // As far right of the middle as it was left of it, so that it covers as many pixels.
        scene.get<Transform>(block).position.x = -left.x;
        const EntityId smoke = scene.createEntity();
        Transform behind;
        behind.position = {0.0f, 1.6f, 4.0f};
        scene.add(smoke, behind);
        scene.add(smoke, thick);
    }});

    REQUIRE(frames.size() == 2u);
    const auto isRed   = [](const glm::vec3& c) { return c.x > 100.0f && c.y < 60.0f; };
    const int alone    = centroid(frames[0], isRed).second;
    const int before   = centroid(frames[1], isRed).second;
    const glm::vec3 in = frames[1].mean(Rect::around(heldPixelOf(scene, eye, left), 3));
    std::printf("  %d red pixels alone, %d before the smoke; the smoke where it was %.0f %.0f %.0f\n", alone, before, in.x, in.y, in.z);
    REQUIRE(alone > 1000);
    REQUIRE(in.y > 60.0f);
    CHECK(static_cast<float>(before) > 0.9f * static_cast<float>(alone));
}

TEST("ambient occlusion darkens where a viewmodel's parts meet, leaves them open where nothing is near, and gives the wall behind none of theirs") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle gray = material(screen.resources(), "test:gray", glm::vec3(0.5f));
    screen.chrome().display.mode = RenderMode::AmbientOcclusion;
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.4f, 4.4f});
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(50.0f);
    // A tray with a block on it, its top 0.2 m under the eye, and the wall it is held into.
    hold(scene, shapes.cube, gray, {0.0f, 1.39f, 4.4f}, {0.5f, 0.02f, 0.4f});
    const EntityId block = hold(scene, shapes.cube, gray, {0.0f, 1.44f, 4.35f}, {0.1f, 0.08f, 0.1f});
    place(scene, shapes.cube, gray, {0.0f, 1.5f, 3.9f}, {8.0f, 8.0f, 1.0f});

    const Rect crease = Rect::around(heldPixelOf(scene, eye, {0.0f, 1.4f, 4.41f}), 2);
    const Rect open   = Rect::around(heldPixelOf(scene, eye, {0.17f, 1.4f, 4.5f}), 2);
    // Just past the tray's side, on the wall.
    const glm::vec2 side = heldPixelOf(scene, eye, {-0.25f, 1.4f, 4.4f});
    const Rect beside    = Rect::around({side.x - 8.0f, side.y}, 2);
    const std::vector<Picture> frames = screen.shots({[&] { scene.add(block, Hidden{}); }});

    REQUIRE(frames.size() == 2u);
    const auto ao = [&](size_t frame, const Rect& at) { return luminance(frames[frame].mean(at)); };
    std::printf(
        "  crease %.1f, without the block %.1f, open %.1f, the wall beside %.1f\n",
        ao(0, crease),
        ao(1, crease),
        ao(0, open),
        ao(0, beside)
    );
    CHECK(ao(0, crease) < 0.8f * ao(1, crease));
    CHECK(ao(1, crease) > 240.0f);
    CHECK(ao(0, open) > 240.0f);
    CHECK(ao(0, beside) > 240.0f);
}

TEST("the ambient light on a held ball comes from where each side of it faces, under ambient occlusion as without") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    // A low sun, no light of its own in the scene: the sky is brighter on the right.
    scene.environment().sky.sunElevation = 5.0f;
    scene.environment().sky.sunAzimuth   = 90.0f;
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(50.0f);
    const glm::vec3 at = {0.0f, 1.6f, 4.4f};
    const MaterialHandle gray = material(screen.resources(), "test:gray", glm::vec3(0.5f), 1.0f);
    hold(scene, shapes.sphere, gray, at, glm::vec3(0.2f));

    const Rect left  = Rect::around(heldPixelOf(scene, eye, at - glm::vec3(0.07f, 0.0f, 0.0f)), 2);
    const Rect right = Rect::around(heldPixelOf(scene, eye, at + glm::vec3(0.07f, 0.0f, 0.0f)), 2);
    const std::vector<Picture> frames = screen.shots({[&] {
        RenderSettings settings = screen.graphics().settings();
        settings.gtao = false;
        screen.graphics().set(settings);
    }});

    REQUIRE(frames.size() == 2u);
    for (const Picture& frame : frames) {
        const float toSky  = luminance(frame.mean(right));
        const float toDark = luminance(frame.mean(left));
        std::printf("  right %.1f, left %.1f\n", toSky, toDark);
        CHECK(toSky > 1.2f * toDark);
    }
}

TEST("a viewmodel's shadow under the sun falls on the viewmodel and not on the world, and one that casts none has none") {
    Screen screen;
    Scene& scene = screen.scene();
    const Shapes shapes(screen.resources());
    const MaterialHandle gray = material(screen.resources(), "test:gray", glm::vec3(0.5f), 1.0f);
    // The sun behind the eye, over its shoulder.
    scene.environment().sky.sunElevation = 40.0f;
    scene.environment().sky.sunAzimuth   = 30.0f;
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 1.6f, 5.0f}, {0.0f, 1.6f, 0.0f});
    scene.get<Camera>(eye).viewmodelFovY = glm::radians(50.0f);
    place(scene, shapes.cube, gray, {0.0f, 1.5f, 3.5f}, {8.0f, 8.0f, 1.0f});
    const glm::vec3 shaded = {0.1f, 1.5f, 4.41f};
    const glm::vec3 half   = {0.15f, 0.15f, 0.01f};
    const glm::vec3 plate  = shaded - glm::vec3(0.05f, 0.0f, half.z);
    hold(scene, shapes.cube, gray, plate, 2.0f * half);
    const EntityId peg = hold(
        scene,
        shapes.sphere,
        gray,
        shaded + 0.08f * scene.environment().sunDirection(),
        glm::vec3(0.05f)
    );

    const Rect inShadow = Rect::around(heldPixelOf(scene, eye, shaded), 2);
    const Rect inSun    = Rect::around(heldPixelOf(scene, eye, plate + glm::vec3(-0.1f, 0.0f, half.z)), 2);
    const std::vector<Picture> frames = screen.shots({[&] { scene.get<Mesh>(peg).castShadows = false; }});

    REQUIRE(frames.size() == 2u);
    const auto light = [&](size_t frame, const Rect& at) { return luminance(frames[frame].mean(at)); };
    std::printf(
        "  shadow %.1f, casting none %.1f, beside it %.1f\n",
        light(0, inShadow),
        light(1, inShadow),
        light(0, inSun)
    );
    CHECK(light(0, inShadow) < 0.7f * light(1, inShadow));
    CHECK(std::abs(light(1, inShadow) - light(1, inSun)) < 6.0f);
    CHECK(std::abs(light(0, inSun) - light(1, inSun)) < 1.0f);

    // Nothing but the plate and the peg on it changed.
    const glm::vec2 low  = heldPixelOf(scene, eye, plate + glm::vec3(-half.x, half.y, half.z)) - 2.0f;
    const glm::vec2 high = heldPixelOf(scene, eye, plate + glm::vec3(half.x, -half.y, half.z)) + 2.0f;
    int outside = 0;
    for (uint32_t y = 0; y < frames[0].height; ++y) {
        for (uint32_t x = 0; x < frames[0].width; ++x) {
            const glm::vec2 pixel(static_cast<float>(x), static_cast<float>(y));
            const bool past = glm::any(glm::lessThan(pixel, low)) || glm::any(glm::greaterThan(pixel, high));
            if (past && frames[0].at(x, y) != frames[1].at(x, y)) ++outside;
        }
    }
    CHECK(outside == 0);
}

TEST("the body that the eye does not see casts on the world, and on a viewmodel under a spot and a point light but not under the sun, while a slab inside that body's box, moving or fixed, shades the viewmodel under each") {
    for (const LightType type : {LightType::Directional, LightType::Spot, LightType::Point}) {
        const bool sunlit = type == LightType::Directional;
        Screen screen;
        Scene& scene = screen.scene();
        const Shapes shapes(screen.resources());
        const MaterialHandle gray = material(screen.resources(), "test:gray", glm::vec3(0.5f), 1.0f);
        // The light behind the eye, over its head, and the body round the eye.
        const glm::vec3 eyeAt = {0.0f, 1.6f, 5.0f};
        scene.environment().sky.sunElevation = sunlit ? 30.0f : -30.0f;
        scene.environment().sky.sunAzimuth   = 0.0f;
        if (sunlit) {
            addSun(scene);
        } else {
            const glm::vec3 lampAt = eyeAt + glm::vec3(0.0f, 2.0f, 3.5f);
            const glm::vec3 toEye  = glm::normalize(eyeAt - lampAt);
            const EntityId  lamp   = addLamp(scene, lampAt, glm::vec3(1.0f), 40.0f, 20.0f);
            scene.get<Light>(lamp).type         = type;
            scene.get<Light>(lamp).shadows      = LightShadows::Live;
            scene.get<Transform>(lamp).rotation = glm::quatLookAt(toEye, glm::vec3(0.0f, 1.0f, 0.0f));
        }
        const EntityId eye = addEye(scene, eyeAt, {0.0f, 1.6f, 0.0f});
        scene.get<Camera>(eye).viewmodelFovY = glm::radians(50.0f);
        place(scene, shapes.cube, gray, {0.0f, 1.5f, 3.0f}, {8.0f, 8.0f, 1.0f});
        const EntityId body = place(scene, shapes.cube, gray, {0.0f, 1.6f, 5.0f}, {1.4f, 1.8f, 0.6f});
        scene.get<Mesh>(body).seenBy = SeenBy::AllButEye;
        // Held within the body's box, as a weapon in its hands is, and the slab behind the eye, on the way to the light.
        const glm::vec3 plate = {0.0f, 1.5f, 4.7f};
        hold(scene, shapes.cube, gray, plate, {0.08f, 0.08f, 0.02f});
        const EntityId slab = place(scene, shapes.cube, gray, {0.0f, 1.75f, 5.15f}, {0.4f, 0.4f, 0.05f});
        scene.add(slab, Hidden{});

        const Rect held = Rect::around(heldPixelOf(scene, eye, plate + glm::vec3(0.0f, 0.0f, 0.01f)), 2);
        const Rect wall = Rect::around(pixelOf(scene, eye, {0.5f, 1.2f, 3.5f}), 2);
        const std::vector<Picture> frames = screen.shots({
            [&] { setHidden(scene, slab, false); },
            [&] { scene.get<Mesh>(slab).movable = false; },
            [&] { for (const EntityId id : {slab, body}) setHidden(scene, id, true); },
        });

        REQUIRE(frames.size() == 4u);
        const auto light = [&](size_t frame, const Rect& at) { return luminance(frames[frame].mean(at)); };
        std::printf(
            "  light %d: held %.1f, behind a moving slab %.1f, a fixed one %.1f, in the open %.1f; the wall %.1f, in the open %.1f\n",
            static_cast<int>(type),
            light(0, held),
            light(1, held),
            light(2, held),
            light(3, held),
            light(0, wall),
            light(3, wall)
        );
        const auto shaded = [&](size_t frame, const Rect& at) { return light(frame, at) < 0.7f * light(3, at); };
        CHECK(shaded(0, wall));
        CHECK(shaded(0, held) == !sunlit);
        if (sunlit) CHECK(std::abs(light(0, held) - light(3, held)) < 1.0f);
        CHECK(shaded(1, held));
        CHECK(shaded(2, held));
    }
}
