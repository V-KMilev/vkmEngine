// Where a material reads its maps, on the pieces that wear it.

#include <array>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "resource/asset/material_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a box-mapped material goes on over pieces that never move as over one, whichever way they are turned, and so do the holes in their shadow, while on pieces that move it starts at each") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.6f)));
    addSun(scene);

    constexpr uint32_t TEXELS = 16;
    MaterialAsset lattice;
    lattice.type          = MaterialType::AlphaMask;
    lattice.boxMapping    = 0.7f;
    lattice.albedoTexture = texture(r, "test:lattice", TEXELS, TextureUsage::Color, [](uint32_t x, uint32_t y) {
        const bool hole = x < TEXELS / 4 && y < TEXELS / 2;
        return glm::vec4(x < TEXELS / 2 ? glm::vec3(0.9f, 0.3f, 0.1f) : glm::vec3(0.1f, 0.3f, 0.8f), hole ? 0.0f : 1.0f);
    });
    const MaterialHandle look = r.add(std::move(lattice), "test:latticed");

    const glm::quat turn = glm::angleAxis(glm::radians(25.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 middle(0.3f, 1.3f, 0.2f);
    const auto panel = [&](float from, float to, bool movable) {
        const glm::vec3 along(0.5f * (from + to), 0.0f, 0.0f);
        const EntityId made = place(scene, shapes.cube, look, middle + turn * along, {to - from, 2.0f, 0.01f}, turn);
        scene.get<Mesh>(made).movable = movable;
        return made;
    };
    const EntityId whole = panel(-1.5f, 1.6f, false);
    std::array<EntityId, 2> halves{};
    addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 0.9f, 0.0f});

    const std::vector<Picture> frames = screen.shots({
        [&] {
            scene.destroyEntity(whole);
            halves = {panel(-1.5f, -0.3f, false), panel(-0.3f, 1.6f, false)};
        },
        [&] {
            for (const EntityId half : halves) scene.destroyEntity(half);
            halves = {panel(-1.5f, -0.3f, true), panel(-0.3f, 1.6f, true)};
        },
    });
    REQUIRE(frames.size() == 3u);
    const float still  = differing(frames[0], frames[1]);
    const float moving = differing(frames[0], frames[2]);
    std::printf("  two still pieces differ from the one in %.4f of the picture, two that move in %.4f\n", still, moving);
    CHECK(still < SAME_SHARE);
    CHECK(moving > 0.02f);
}

TEST("a layered material of one layer draws as that layer's material does alone, its color, normal, occlusion, roughness and metallic alike") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addSun(scene);
    addLamp(scene, {1.5f, 1.5f, 1.5f}, glm::vec3(1.0f), 20.0f, 8.0f);
    // Each map one value, so that how each is filtered tells nothing apart, and no two channels alike.
    const auto flat = [&](const char* name, TextureUsage usage, const glm::vec4& value) {
        return texture(r, name, 4, usage, [&](uint32_t, uint32_t) { return value; });
    };
    MaterialAsset look;
    look.albedo                     = {0.9f, 0.8f, 0.7f, 1.0f};
    look.ao                         = 0.9f;
    look.roughness                  = 0.8f;
    look.metallic                   = 0.7f;
    look.albedoTexture              = flat("test:color", TextureUsage::Color, {0.9f, 0.5f, 0.3f, 1.0f});
    look.normalTexture              = flat("test:tilt", TextureUsage::Normal, {0.8f, 0.4f, 0.0f, 0.0f});
    look.aoMetallicRoughnessTexture = flat("test:combined", TextureUsage::Data, {0.3f, 0.4f, 0.9f, 1.0f});
    const MaterialHandle alone = r.add(std::move(look), "test:alone");
    MaterialAsset blended;
    blended.layers[0]    = alone;
    blended.layerWeights = flat("test:weights", TextureUsage::Data, {1.0f, 0.0f, 0.0f, 0.0f});
    const MaterialHandle layered = r.add(std::move(blended), "test:layered");
    const EntityId floor = addFloor(scene, shapes, alone);
    addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 0.0f, 0.0f});

    const std::vector<Picture> frames = screen.shots({[&] { scene.get<Mesh>(floor).material = layered; }});
    REQUIRE(frames.size() == 2u);
    const float apart = differing(frames[0], frames[1]);
    std::printf("  %.4f of the picture apart\n", apart);
    CHECK(apart < SAME_SHARE);
}
