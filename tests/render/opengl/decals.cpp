// A decal paints its material on what lies in its box, tinted by its color and lit as the surface under it.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/component/effect/decal.h"

#include "harness/check.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

EntityId stain(Scene& scene, MaterialHandle paint, const glm::vec3& at, const glm::vec3& color) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    pose.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    pose.scale    = {2.0f, 2.0f, 0.4f};
    scene.add(id, pose);
    Decal decal;
    decal.material = paint;
    decal.color    = color;
    scene.add(id, decal);
    return id;
}

bool nearer(const glm::vec3& decal, const glm::vec3& floor, const glm::vec3& other) {
    const auto apart = [](const glm::vec3& a, const glm::vec3& b) {
        const glm::vec3 ratio = glm::log(glm::max(a, glm::vec3(1.0f)) / glm::max(b, glm::vec3(1.0f)));
        return std::abs(ratio.r) + std::abs(ratio.g) + std::abs(ratio.b);
    };
    return apart(decal, floor) < apart(decal, other);
}

void say(const char* where, const glm::vec3& decal, const glm::vec3& floor) {
    std::printf(
        "  %s: the decal (%.1f, %.1f, %.1f), the floor (%.1f, %.1f, %.1f)\n",
        where,
        static_cast<double>(decal.r),
        static_cast<double>(decal.g),
        static_cast<double>(decal.b),
        static_cast<double>(floor.r),
        static_cast<double>(floor.g),
        static_cast<double>(floor.b)
    );
}

} // namespace

TEST("a decal's color tints its material, so one material lands in a color each") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    const MaterialHandle white = material(r, "test:paint", glm::vec3(1.0f));
    const glm::vec3 left(-1.5f, 0.0f, 0.0f);
    const glm::vec3 right(1.5f, 0.0f, 0.0f);
    stain(scene, white, left, {1.0f, 0.05f, 0.05f});
    stain(scene, white, right, {0.05f, 0.05f, 1.0f});
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 4.0f}, glm::vec3(0.0f));

    const Picture frame  = screen.shot();
    const glm::vec3 red  = frame.mean(Rect::around(pixelOf(scene, eye, left), 3));
    const glm::vec3 blue = frame.mean(Rect::around(pixelOf(scene, eye, right), 3));
    std::printf(
        "  left (%.0f, %.0f, %.0f), right (%.0f, %.0f, %.0f)\n",
        red.r,
        red.g,
        red.b,
        blue.r,
        blue.g,
        blue.b
    );
    CHECK(red.r > 2.0f * red.g);
    CHECK(red.r > 2.0f * red.b);
    CHECK(blue.b > 2.0f * blue.r);
    CHECK(blue.b > 2.0f * blue.g);
}

TEST("a decal is lit as the floor beside it: by an irradiance volume over a probe's box and the sky, and by the probe in its box and the sky out of it once the volume is gone") {
    // No sun: a decal painted the floor's color looks like the floor beside it, unless it reads its light at another point. Above, out of the frame, a red panel is all the probe and the volume see; the sky is blue.
    // The volume fades in over one cell up from the floor. The floor reads it a little above itself and takes part of it; a point on the floor itself takes none.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const MaterialHandle plaster = material(r, "test:floor", glm::vec3(0.5f), 1.0f);
    addFloor(scene, shapes, plaster);
    MaterialAsset glow;
    glow.albedo   = {0.0f, 0.0f, 0.0f, 1.0f};
    glow.emission = {4.0f, 0.0f, 0.0f};
    place(scene, shapes.cube, r.add(std::move(glow), "test:glow"), {0.0f, 4.0f, 0.0f}, {16.0f, 0.2f, 16.0f});

    const glm::vec3 boxed(-3.0f, 0.0f, 0.0f);
    const glm::vec3 open(3.0f, 0.0f, 0.0f);
    const EntityId probe = scene.createEntity();
    Transform low;
    low.position = boxed + glm::vec3(0.0f, 0.5f, 0.0f);
    scene.add(probe, low);
    ReflectionProbe captured;
    captured.halfExtents = {2.5f, 0.6f, 2.5f};
    captured.falloff     = 0.0f;
    scene.add(probe, captured);

    const EntityId volume = scene.createEntity();
    Transform over;
    over.position = {0.0f, 4.0f, 0.0f};
    scene.add(volume, over);
    IrradianceVolume grid;
    grid.halfExtents   = {8.0f, 4.0f, 8.0f};
    grid.resolutionX   = 2;
    grid.resolutionY   = 2;
    grid.resolutionZ   = 2;
    grid.blendDistance = 2.0f * grid.halfExtents.y / static_cast<float>(grid.resolutionY);
    scene.add(volume, grid);

    stain(scene, plaster, boxed, glm::vec3(1.0f));
    stain(scene, plaster, open, glm::vec3(1.0f));
    const EntityId eye = addEye(scene, {0.0f, 3.4f, 4.5f}, {0.0f, 0.0f, 0.5f});

    const std::vector<Picture> frames = screen.shots({[&] { scene.destroyEntity(volume); }});
    REQUIRE(frames.size() == 2u);
    const glm::vec3 aside(0.0f, 0.0f, 1.75f);
    std::vector<glm::vec3> decals[2];
    std::vector<glm::vec3> floors[2];
    for (const Picture& frame : frames) {
        for (int at = 0; at < 2; ++at) {
            const glm::vec3 spot = at == 0 ? boxed : open;
            decals[at].push_back(frame.mean(Rect::around(pixelOf(scene, eye, spot), 3)));
            floors[at].push_back(frame.mean(Rect::around(pixelOf(scene, eye, spot + aside), 3)));
        }
    }
    const char* SIGHTS[] = {"volume over both", "volume gone"};
    for (size_t shot = 0; shot < frames.size(); ++shot) {
        say((std::string(SIGHTS[shot]) + ", in the box").c_str(), decals[0][shot], floors[0][shot]);
        say((std::string(SIGHTS[shot]) + ", out of it").c_str(), decals[1][shot], floors[1][shot]);
    }
    // The probe's light against the sky's, with the volume and without.
    for (size_t shot = 0; shot < frames.size(); ++shot) {
        CHECK(nearer(decals[0][shot], floors[0][shot], floors[1][shot]));
        CHECK(nearer(decals[1][shot], floors[1][shot], floors[0][shot]));
    }
    // The volume's light against none, out of the probe's box; in it the probe sees the same red panel.
    CHECK(nearer(decals[1][0], floors[1][0], floors[1][1]));
    CHECK(nearer(decals[1][1], floors[1][1], floors[1][0]));
}

TEST("a decal on a fixed floor under a fixed roof takes the sky the roof shuts out of the floor, as the floor beside it does") {
    // Sky alone: the bake leaves the floor under the roof a share of the sky. A decal lit by the open sky there would look like the floor out in the open.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const MaterialHandle plaster = material(r, "test:floor", glm::vec3(0.5f), 1.0f);
    scene.get<Mesh>(addFloor(scene, shapes, plaster)).movable = false;
    const EntityId roof = place(scene, shapes.cube, plaster, {-5.0f, 1.7f, 0.0f}, {10.0f, 0.4f, 14.0f});
    scene.get<Mesh>(roof).movable = false;
    const glm::vec3 under(-3.0f, 0.0f, 0.0f);
    const glm::vec3 open(3.0f, 0.0f, 0.0f);
    stain(scene, plaster, under, glm::vec3(1.0f));
    stain(scene, plaster, open, glm::vec3(1.0f));
    const EntityId eye = addEye(scene, {0.0f, 1.0f, 8.0f}, glm::vec3(0.0f));

    const Picture frame = screen.shot();
    const glm::vec3 aside(0.0f, 0.0f, 1.75f);
    const auto seen = [&](const glm::vec3& at) {
        return frame.mean(Rect::around(pixelOf(scene, eye, at), 3));
    };
    say("under the roof", seen(under), seen(under + aside));
    say("in the open", seen(open), seen(open + aside));
    CHECK(nearer(seen(under), seen(under + aside), seen(open + aside)));
    CHECK(nearer(seen(open), seen(open + aside), seen(under + aside)));
}
