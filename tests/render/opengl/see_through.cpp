// What is seen through: the order that see-through surfaces and smoke blend in, the light that glass lets through, and how far it bends what is behind it.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"
#include "io/project/render_settings.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_params.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

const glm::vec3 MIDDLE(0.0f, 1.0f, 0.0f);                              ///< Where what blends stands.
const Rect      SEEN = Rect::around({WIDTH / 2.0f, HEIGHT / 2.0f}, 3);  ///< The middle of a picture, where every eye here looks.

// A pane that stands @p along meters down z from its mesh's origin, as a part of a model does whose parts share one.
MeshHandle paneFromOrigin(ResourceManager& resources, const std::string& name, float along) {
    MeshAsset made = engineShape(EngineShapes::CUBE);
    for (Vertex& vertex : made.vertices) {
        vertex.position = vertex.position * glm::vec3(2.0f, 2.0f, 0.02f) + glm::vec3(0.0f, 0.0f, along);
    }
    made.computeAndSetBounds();
    return resources.add(std::move(made), name);
}

// One card that stays at @p at in a light of its own, so no other changes it.
void puff(
    Scene& scene,
    const glm::vec3& at,
    const glm::vec4& color,
    float size = 0.2f,
    ParticleBlend blend = ParticleBlend::Alpha
) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    ParticleEmitter smoke;
    smoke.blend        = blend;
    smoke.emission     = 1.0f;
    smoke.shape        = EmitShape::Point;
    smoke.rate         = 0.0f;
    smoke.burst        = 1;
    smoke.speed        = {0.0f, 0.0f};
    smoke.lifetime     = {1000.0f, 1000.0f};
    smoke.acceleration = glm::vec3(0.0f);
    smoke.size         = {size, size};
    smoke.softness     = 0.0f;
    smoke.color.keys   = {{0.0f, color}};
    smoke.sizeOverLife.keys.clear();
    scene.add(id, smoke);
}

} // namespace

TEST("of what is seen through, the nearer lies on top, and two at one distance keep their order whatever else is drawn") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which they show
    const glm::vec3 redLight(0.3f, 0.0f, 0.0f);
    const glm::vec3 greenLight(0.0f, 0.3f, 0.0f);
    const MaterialHandle red   = glowing(r, "test:red", redLight);
    const MaterialHandle green = glowing(r, "test:green", greenLight);
    // In the middle two panes that share an origin, their meshes standing apart, the red one toward the eye. On its left two boxes in one place, and on its right two puffs of smoke.
    place(scene, paneFromOrigin(r, "test:toward", 1.0f), red, MIDDLE);
    place(scene, paneFromOrigin(r, "test:away", -1.0f), green, MIDDLE);
    const glm::vec3 boxes = MIDDLE - glm::vec3(2.5f, 0.0f, 0.0f);
    for (const MaterialHandle& look : {red, green}) place(scene, shapes.cube, look, boxes);
    const glm::vec3 smoke = MIDDLE + glm::vec3(2.5f, 0.0f, 0.0f);
    for (const glm::vec3& light : {redLight, greenLight}) puff(scene, smoke, glm::vec4(light, 0.5f));
    const EntityId eye    = addEye(scene, MIDDLE + glm::vec3(0.0f, 0.0f, 4.0f), MIDDLE);
    const Rect boxesSeen  = Rect::around(pixelOf(scene, eye, boxes + glm::vec3(0.0f, 0.0f, 0.5f)), 3);
    const Rect smokeSeen  = Rect::around(pixelOf(scene, eye, smoke), 3);

    const std::vector<Picture> frames = screen.shots({
        [&] {
            // Low in front of them. Past sixteen elements std::sort no longer leaves equal ones as they came.
            for (int i = 0; i < 20; ++i) {
                const float across = 0.25f * static_cast<float>(i);
                place(scene, shapes.cube, red, {-3.0f + across, 0.2f, 2.0f - 0.5f * static_cast<float>(i % 4)}, glm::vec3(0.1f));
                puff(scene, {-2.0f + across, 0.3f, 1.0f}, glm::vec4(redLight, 0.5f));
            }
        },
        [&] {
            Transform& pose = scene.get<Transform>(eye);
            pose.position = MIDDLE - glm::vec3(0.0f, 0.0f, 4.0f);
            pose.rotation = glm::quatLookAt(glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        },
    });
    REQUIRE(frames.size() == 3u);
    const glm::vec3 redNearer   = frames[1].mean(SEEN);
    const glm::vec3 greenNearer = frames[2].mean(SEEN);
    std::printf("  the red pane nearer: red %.0f, green %.0f; the green one: red %.0f, green %.0f\n", redNearer.x, redNearer.y, greenNearer.x, greenNearer.y);
    // The one on top gives twice the light of the one it half covers.
    CHECK(redNearer.x > 1.2f * redNearer.y);
    CHECK(greenNearer.y > 1.2f * greenNearer.x);
    for (const Rect& tied : {boxesSeen, smokeSeen}) {
        const glm::vec3 alone   = frames[0].mean(tied);
        const glm::vec3 crowded = frames[1].mean(tied);
        std::printf("  two in one place alone: red %.0f, green %.0f; among others: red %.0f, green %.0f\n", alone.x, alone.y, crowded.x, crowded.y);
        REQUIRE(alone.y > 1.2f * alone.x);
        CHECK_NEAR(crowded, alone, static_cast<float>(SAME_LEVELS));
    }
}

TEST("smoke and flames behind glass are seen through it, and smoke before it lies over it, at both sizes that smoke is drawn at") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which they show
    place(scene, shapes.cube, glowing(r, "test:green", {0.0f, 0.3f, 0.0f}), MIDDLE, {4.0f, 2.0f, 0.02f});
    const glm::vec4 red(0.3f, 0.0f, 0.0f, 0.5f);
    const glm::vec3 behind = MIDDLE + glm::vec3(-1.0f, 0.0f, -1.0f);
    const glm::vec3 before = MIDDLE + glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 flame  = MIDDLE + glm::vec3(1.0f, 0.0f, -1.0f);
    const glm::vec3 bare   = MIDDLE + glm::vec3(3.3f, 0.0f, -1.0f);   // past the pane's right edge
    const glm::vec3 edge   = MIDDLE + glm::vec3(-2.5f, 0.0f, -1.0f);  // where the pane's left edge is seen
    puff(scene, behind, red);
    puff(scene, before, red);
    for (const glm::vec3& at : {flame, bare}) puff(scene, at, red, 0.2f, ParticleBlend::Additive);
    puff(scene, edge, glm::vec4(glm::vec3(red), 1.0f), 0.8f);
    const EntityId eye = addEye(scene, MIDDLE + glm::vec3(0.0f, 0.0f, 4.0f), MIDDLE);

    const std::vector<Picture> frames = screen.shots({
        [&] {
            // Smoke too clear to see that covers the picture often enough for all of it to be drawn at half size.
            for (int i = 0; i < 16; ++i) puff(scene, MIDDLE - glm::vec3(0.0f, 0.0f, 3.0f), glm::vec4(0.0f), 4.0f);
        },
        [&] {
            RenderSettings single = screen.graphics().settings();
            single.msaaSamples = 1;
            screen.graphics().set(single);
        },
    });
    REQUIRE(frames.size() == 3u);
    for (const Picture& frame : frames) {
        const auto seen = [&](const glm::vec3& at) { return frame.mean(Rect::around(pixelOf(scene, eye, at), 3)); };
        std::printf("  smoke behind: red %.0f, green %.0f; before: red %.0f, green %.0f; a flame behind: red %.0f, with no glass %.0f\n", seen(behind).x, seen(behind).y, seen(before).x, seen(before).y, seen(flame).x, seen(bare).x);
        // The one on top gives twice the light of the one it half covers.
        CHECK(seen(behind).y > 1.2f * seen(behind).x);
        CHECK(seen(before).x > 1.2f * seen(before).y);
        CHECK(seen(flame).x < 0.8f * seen(bare).x);

        // The smoke behind the pane's edge is seen through the pane up to the edge and bare from there on, but for the pixel that the edge crosses.
        const glm::vec2 across = pixelOf(scene, eye, edge);
        const auto redAt = [&](int x) { return frame.at(static_cast<uint32_t>(across.x) + x, static_cast<uint32_t>(across.y)).x; };
        const auto same  = [&](int x, int as) { return std::abs(redAt(x) - redAt(as)) <= static_cast<float>(SAME_LEVELS); };
        int neither = 0;
        for (int x = -6; x <= 6; ++x) neither += !same(x, -8) && !same(x, 8);
        std::printf("    across the pane's edge: red %.0f bare, %.0f through the pane, %d pixels are neither\n", redAt(-8), redAt(8), neither);
        CHECK(redAt(-8) > 1.2f * redAt(8));
        CHECK(neither <= 1);
    }
}

TEST("clear glass casts no shadow, and casts one where its transmission or the mask of it stops the light") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f), 1.0f));
    MaterialAsset clear;
    clear.type         = MaterialType::Transparent;
    clear.transmission = 1.0f;
    const MaterialHandle glass = r.add(std::move(clear), "test:glass");
    const TextureHandle stopped = texture(r, "test:stopped", 4, TextureUsage::Data, [](uint32_t, uint32_t) { return glm::vec4(0.0f); });
    // From +X, 45 degrees up: the pane shades the floor as far toward -X of it as it stands high.
    scene.environment().sky.sunElevation = 45.0f;
    scene.environment().sky.sunAzimuth   = 90.0f;
    addSun(scene);
    const EntityId pane = place(scene, shapes.cube, glass, {3.0f, 3.0f, 0.0f}, {2.0f, 0.05f, 2.0f});
    addEye(scene, {0.0f, 3.0f, 5.0f}, glm::vec3(0.0f));

    const auto lets = [&](float transmission, const TextureHandle& mask) {
        MaterialAsset& look = r.edit(glass);
        look.transmission        = transmission;
        look.transmissionTexture = mask;
        r.commit(glass);
    };
    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Mesh>(pane).castShadows = false; },
        [&] {
            scene.get<Mesh>(pane).castShadows = true;
            lets(0.0f, {});
        },
        [&] { lets(1.0f, stopped); },
    });
    REQUIRE(frames.size() == 4u);
    const auto light = [&](size_t frame) { return luminance(frames[frame].mean(SEEN)); };
    std::printf("  the floor under clear glass %.0f, under none %.0f, under solid glass %.0f, under a mask that stops it %.0f\n", light(0), light(1), light(2), light(3));
    CHECK(std::abs(light(0) - light(1)) < 1.0f);
    CHECK(light(2) < 0.7f * light(1));
    CHECK(light(3) < 0.7f * light(1));
}

TEST("a slanted pane of glass shows what is behind it where it is while it is thin, and aside where it is thick") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    scene.environment().sky.sunElevation = -30.0f;  // a dark sky, against which the wall shows
    MaterialAsset lit;
    lit.emission = glm::vec3(0.3f);
    // From the middle of the picture to its right.
    place(scene, shapes.cube, r.add(std::move(lit), "test:wall"), MIDDLE + glm::vec3(4.0f, 0.0f, 0.0f), {8.0f, 8.0f, 0.1f});
    MaterialAsset clear;
    clear.type         = MaterialType::Transparent;
    clear.transmission = 1.0f;
    const MaterialHandle glass = r.add(std::move(clear), "test:glass");
    const glm::quat slant = glm::angleAxis(glm::radians(60.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId pane = place(scene, shapes.cube, glass, MIDDLE + glm::vec3(0.0f, 0.0f, 3.0f), {1.0f, 1.0f, 0.01f}, slant);
    addEye(scene, MIDDLE + glm::vec3(0.0f, 0.0f, 4.0f), MIDDLE);

    const std::vector<Picture> frames = screen.shots({
        [&] {
            r.edit(glass).thicknessFactor = 0.3f;
            r.commit(glass);
        },
        [&] { scene.add(pane, Hidden{}); },
    });
    REQUIRE(frames.size() == 3u);
    // Beside the wall's edge, nearer to it than a thick pane bends.
    const auto beside = [&](size_t frame, float pixels) {
        return luminance(frames[frame].mean(Rect::around({WIDTH / 2.0f + pixels, HEIGHT / 2.0f}, 2)));
    };
    const float wall = beside(2, 6.0f);
    std::printf(
        "  left and right of the edge: %.0f and %.0f through a thin pane, %.0f and %.0f through a thick one, %.0f and %.0f through none\n",
        beside(0, -6.0f),
        beside(0, 6.0f),
        beside(1, -6.0f),
        beside(1, 6.0f),
        beside(2, -6.0f),
        wall
    );
    REQUIRE(beside(2, -6.0f) < 0.5f * wall);
    CHECK(beside(0, 6.0f) > 0.8f * wall);
    CHECK(beside(0, -6.0f) < 0.5f * wall);
    CHECK(beside(1, 6.0f) < 0.5f * wall);
}
