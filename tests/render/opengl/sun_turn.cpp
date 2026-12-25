// The sun's layers of the fixed casters (GLSunLayerCache) as the sun turns and the casters change.

#include <cstdio>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "core/graphics.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a sun turned far in a frame casts every fixed shadow where it now falls in that frame, as the frames after it do") {
    Screen screen;
    // No soft shadows, no screen-space work and a sky that does not aim the sun, so the frames after the turn differ only in its shadows.
    screen.drawAt(GraphicsPreset::Performance);
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    scene.environment().sky.procedural = false;
    const Shapes shapes(r);
    const auto fixed = [&](const glm::vec3& at, const glm::vec3& size, const std::string& name, const glm::vec3& color) {
        scene.get<Mesh>(place(scene, shapes.cube, material(r, name, color), at, size)).movable = false;
    };
    fixed({0.0f, -0.5f, -40.0f}, {120.0f, 1.0f, 120.0f}, "test:ground", glm::vec3(0.6f));
    // Columns from near to far, through the cascades.
    int column = 0;
    for (const float z : {0.0f, -8.0f, -20.0f, -45.0f, -80.0f}) {
        fixed({1.5f, 2.0f, z}, {1.0f, 4.0f, 1.0f}, "test:column" + std::to_string(column++), {0.8f, 0.3f, 0.2f});
    }
    const EntityId sun = addSun(scene);
    addEye(scene, {0.0f, 3.0f, 8.0f}, {0.0f, 0.0f, -30.0f});

    constexpr int TURNED = 30;  // frames before the sun turns
    constexpr int AFTER  = 30;  // frames from the turn to the frame the first after it is compared with
    Picture before;
    Picture first;
    Picture later;
    screen.play(TURNED + AFTER, [&](int frame) {
        if (frame == TURNED) {
            before = screen.picture();
            Transform& pose = scene.get<Transform>(sun);
            pose.rotation   = glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f)) * pose.rotation;
        }
        if (frame == TURNED + 1) first = screen.picture();
        if (frame == TURNED + AFTER) later = screen.picture();
    });

    // The turn moved the shadows.
    const float turned = differing(before, later);
    const float apart  = differing(first, later);
    std::printf("  the turn moved %.4f of the frame\n", turned);
    REQUIRE(turned > 0.0f);
    std::printf("  %.4f of the frame after the turn apart from %d frames on, %.3f levels on average\n", apart, AFTER, meanApart(first, later));
    CHECK(apart == 0.0f);
}

TEST("fixed casters moved, hidden and shown again leave the shadows that the sun's layers drawn whole show") {
    Screen screen;
    screen.drawAt(GraphicsPreset::Performance);
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const MaterialHandle look = material(r, "test:post", glm::vec3(0.6f));
    const auto fixed = [&](const glm::vec3& at, const glm::vec3& size) {
        const EntityId id = place(scene, shapes.cube, look, at, size);
        scene.get<Mesh>(id).movable = false;
        return id;
    };
    // Under the posts and their shadows alone, as its lightmap is baked again with each change of them.
    fixed({0.0f, -0.5f, -2.5f}, {20.0f, 1.0f, 20.0f});
    // Close enough that each one's shadow falls across the next.
    std::vector<EntityId> posts;
    for (int i = 0; i < 48; ++i) posts.push_back(fixed({float(i % 8) - 3.5f, 0.6f, -float(i / 8)}, {0.2f, 1.2f, 0.2f}));
    scene.environment().sky.sunElevation = 30.0f;
    addSun(scene);
    addEye(scene, {0.0f, 5.0f, 5.0f}, {0.0f, 0.0f, -2.0f});
    const auto resolution = [&](uint32_t texels) {
        return [&screen, texels] {
            RenderSettings settings   = screen.graphics().settings();
            settings.shadowResolution = texels;
            screen.graphics().set(settings);
        };
    };
    const uint32_t edge = screen.graphics().settings().shadowResolution;

    // A new resolution and the old one again have every layer drawn whole.
    const std::vector<Picture> frames = screen.shots({
        [&] {
            for (size_t i = 0; i < posts.size(); i += 5) scene.get<Transform>(posts[i]).position += glm::vec3(0.4f, 0.0f, 0.3f);
            for (size_t i = 1; i < posts.size(); i += 5) setHidden(scene, posts[i], true);
        },
        [&] { setHidden(scene, posts[6], false); },
        resolution(edge == RenderSettings::SHADOW_RESOLUTIONS[0] ? RenderSettings::SHADOW_RESOLUTIONS[1] : RenderSettings::SHADOW_RESOLUTIONS[0]),
        resolution(edge),
    });

    REQUIRE(frames.size() == 5u);
    CHECK(differing(frames[0], frames[1]) > 0.01f);
    CHECK(differing(frames[2], frames[4], 0) == 0.0f);
}
