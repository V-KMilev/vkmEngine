// A decal lays its material on what lies in its box, tinted by its color and lit as the surface under it: on what is opaque and what is not, its color, roughness and normal alike, a later decal over an earlier one. The surfaces the prepass drew take it from the box draw, the see-through ones from the cells, and both look the same.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "asset/gl_asset_mirror.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/render/mesh.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "io/project/render_settings.h"
#include "storage/gl_decal_bins.h"

#include "harness/check.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// Projected down onto the floor at @p at; its box's X runs along the world's.
EntityId stain(
    Scene& scene,
    MaterialHandle paint,
    const glm::vec3& at,
    const glm::vec3& color,
    LandsOn lands = LandsOn::All,
    const glm::vec3& size = {2.0f, 2.0f, 0.4f}
) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    pose.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    pose.scale    = size;
    scene.add(id, pose);
    Decal decal;
    decal.material = paint;
    decal.color    = color;
    decal.landsOn  = lands;
    scene.add(id, decal);
    return id;
}

// A clear see-through sheet @p size across, lying flat with its top at @p top: the cells lay its decals.
EntityId addSheet(Scene& scene, ResourceManager& r, const Shapes& shapes, const glm::vec3& top, const glm::vec2& size) {
    MaterialAsset glass;
    glass.type      = MaterialType::Transparent;
    glass.albedo    = {0.9f, 0.95f, 1.0f, 0.15f};
    glass.roughness = 0.05f;
    constexpr float THICK = 0.05f;
    return place(scene, shapes.cube, r.add(std::move(glass), "test:sheet"), top - glm::vec3(0.0f, THICK / 2.0f, 0.0f), {size.x, THICK, size.y});
}

// The channel @p color is strongest in.
glm::length_t strongest(const glm::vec3& color) {
    if (color.x >= color.y && color.x >= color.z) return 0;
    return color.y >= color.z ? 1 : 2;
}

// Whether @p color is mostly red, and so the red paint.
bool reddish(const glm::vec3& color) {
    return color.x > 2.0f * color.y && color.x > 2.0f * color.z;
}

// The mean color about @p at as @p eye sees it.
glm::vec3 seenAt(const Picture& frame, Scene& scene, EntityId eye, const glm::vec3& at) {
    return frame.mean(Rect::around(pixelOf(scene, eye, at), 2));
}

// How far the pixels about @p at stray from their mean as @p eye sees it: far where a map finer than a pixel is sampled unfiltered.
float spreadAt(const Picture& frame, Scene& scene, EntityId eye, const glm::vec3& at) {
    const Rect rect = Rect::around(pixelOf(scene, eye, at), 2);
    const glm::vec3 mean = frame.mean(rect);
    float sum = 0.0f;
    for (uint32_t y = rect.y0; y < rect.y1; ++y) {
        for (uint32_t x = rect.x0; x < rect.x1; ++x) sum += glm::length(frame.at(x, y) - mean);
    }
    return sum / static_cast<float>((rect.x1 - rect.x0) * (rect.y1 - rect.y0));
}

void sayColor(const char* what, const glm::vec3& color) {
    std::printf("  %s (%.0f, %.0f, %.0f)\n", what, static_cast<double>(color.x), static_cast<double>(color.y), static_cast<double>(color.z));
}

bool nearer(const glm::vec3& decal, const glm::vec3& floor, const glm::vec3& other) {
    const auto apart = [](const glm::vec3& a, const glm::vec3& b) {
        const glm::vec3 ratio = glm::log(glm::max(a, glm::vec3(1.0f)) / glm::max(b, glm::vec3(1.0f)));
        return std::abs(ratio.x) + std::abs(ratio.y) + std::abs(ratio.z);
    };
    return apart(decal, floor) < apart(decal, other);
}

void say(const char* where, const glm::vec3& decal, const glm::vec3& floor) {
    std::printf(
        "  %s: the decal (%.1f, %.1f, %.1f), the floor (%.1f, %.1f, %.1f)\n",
        where,
        static_cast<double>(decal.x),
        static_cast<double>(decal.y),
        static_cast<double>(decal.z),
        static_cast<double>(floor.x),
        static_cast<double>(floor.y),
        static_cast<double>(floor.z)
    );
}

} // namespace

TEST("a decal is lit as the floor beside it, whatever lights that floor") {
    // No sun: a decal painted the floor's color looks like the floor beside it, unless it reads its light at another point. Above, out of the frame, a red panel is all the probe and the volume see; the sky is blue. The volume fades in over one cell up from the floor. The floor reads it a little above itself and takes part of it; a point on the floor itself takes none.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const MaterialHandle plaster = material(r, "test:floor", glm::vec3(0.5f), 1.0f);
    MaterialAsset glow;
    glow.albedo   = {0.0f, 0.0f, 0.0f, 1.0f};
    glow.emission = {4.0f, 0.0f, 0.0f};
    const MaterialHandle red = r.add(std::move(glow), "test:glow");
    for (const EntityId fixed : {
        addFloor(scene, shapes, plaster),
        place(scene, shapes.cube, red, {0.0f, 4.0f, 0.0f}, {16.0f, 0.2f, 16.0f}),
    }) scene.get<Mesh>(fixed).movable = false;

    const glm::vec3 boxed(-3.0f, 0.0f, 0.0f);
    const glm::vec3 unboxed(3.0f, 0.0f, 0.0f);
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
    grid.spacing       = 4.0f;
    grid.blendDistance = grid.spacing;
    scene.add(volume, grid);
    const EntityId eye = addEye(scene, {0.0f, 3.4f, 4.5f}, {0.0f, 0.0f, 0.5f});

    // Far off, a fixed floor under the sky alone, half of it under a fixed roof: its bake leaves it a share of the sky there.
    const glm::vec3 away(100.0f, 0.0f, 0.0f);
    const glm::vec3 roofed = away + boxed;
    const glm::vec3 open   = away + unboxed;
    for (const EntityId fixed : {
        place(scene, shapes.cube, plaster, away - glm::vec3(0.0f, 0.5f, 0.0f), {40.0f, 1.0f, 40.0f}),
        place(scene, shapes.cube, plaster, away + glm::vec3(-5.0f, 1.7f, 0.0f), {10.0f, 0.4f, 14.0f}),
    }) scene.get<Mesh>(fixed).movable = false;
    const EntityId eyeAway = addEye(scene, away + glm::vec3(0.0f, 1.0f, 8.0f), away);
    scene.get<Camera>(eyeAway).active = false;
    for (const glm::vec3& at : {boxed, unboxed, roofed, open}) stain(scene, plaster, at, glm::vec3(1.0f));

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.destroyEntity(volume); },
        [&] {
            scene.get<Camera>(eye).active     = false;
            scene.get<Camera>(eyeAway).active = true;
        },
    });
    REQUIRE(frames.size() == 3u);
    const EntityId eyes[] = {eye, eye, eyeAway};
    const auto seen = [&](size_t shot, const glm::vec3& at) {
        return frames[shot].mean(Rect::around(pixelOf(scene, eyes[shot], at), 3));
    };
    const glm::vec3 aside(0.0f, 0.0f, 1.75f);
    // The decal at @p at looks like the floor beside it, and not like the floor by the decal at @p other, which is lit otherwise.
    const auto asBeside = [&](const char* where, size_t shot, const glm::vec3& at, const glm::vec3& other) {
        say(where, seen(shot, at), seen(shot, at + aside));
        CHECK(nearer(seen(shot, at), seen(shot, at + aside), seen(shot, other + aside)));
    };
    asBeside("volume over both, in the probe's box", 0, boxed, unboxed);
    asBeside("volume over both, out of it", 0, unboxed, boxed);
    asBeside("volume gone, in the probe's box", 1, boxed, unboxed);
    asBeside("volume gone, out of it", 1, unboxed, boxed);
    asBeside("under the roof", 2, roofed, open);
    asBeside("in the open", 2, open, roofed);
    // The volume's light against none, out of the probe's box; in it the probe sees the same red panel.
    CHECK(nearer(seen(0, unboxed), seen(0, unboxed + aside), seen(1, unboxed + aside)));
    CHECK(nearer(seen(1, unboxed), seen(1, unboxed + aside), seen(0, unboxed + aside)));
}

TEST("a decal lands on an alpha-masked surface and on a see-through one where their maps are solid, and the holes in them stay holes") {
    // Two panels of leaves before the sky, each solid but for a stripe down its middle: nothing opaque lies in the decals' boxes.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    constexpr uint32_t TEXELS = 16;
    MaterialAsset leaves;
    leaves.doubleSided   = true;
    leaves.albedo        = {1.0f, 1.0f, 1.0f, 1.0f};
    leaves.albedoTexture = texture(r, "test:leaves", TEXELS, TextureUsage::Color, [](uint32_t x, uint32_t) {
        const bool hole = x >= TEXELS * 3 / 8 && x < TEXELS * 5 / 8;
        return glm::vec4(0.2f, 0.7f, 0.2f, hole ? 0.0f : 1.0f);
    });
    struct Panel {
        const char*  name;
        MaterialType type;
        glm::vec3    middle;
    };
    const std::array<Panel, 2> panels = {{
        {"alpha-masked", MaterialType::AlphaMask, {-1.3f, 2.0f, 0.0f}},
        {"see-through", MaterialType::Transparent, {1.3f, 2.0f, 0.0f}},
    }};
    const MaterialHandle white = material(r, "test:paint", glm::vec3(1.0f));
    for (const Panel& panel : panels) {
        leaves.type = panel.type;
        const EntityId sheet = place(scene, shapes.cube, r.add(MaterialAsset(leaves), std::string("test:") + panel.name), panel.middle, {2.0f, 2.0f, 0.05f});
        scene.get<Mesh>(sheet).movable = false;

        // Its box faces the eye, so it projects along -Z onto the leaves' near face.
        const EntityId paint = scene.createEntity();
        Transform pose;
        pose.position = panel.middle;
        pose.scale    = {1.6f, 1.6f, 0.4f};
        scene.add(paint, pose);
        Decal decal;
        decal.material = white;
        decal.color    = {1.0f, 0.05f, 0.05f};
        scene.add(paint, decal);
    }
    // Small boxes beside the leaves, over nothing, make the median decal and so the cells small: each panel's decal spans many.
    for (const float x : {-2.7f, 0.0f, 2.7f}) stain(scene, white, {x, 2.0f, 0.0f}, glm::vec3(1.0f), LandsOn::All, glm::vec3(0.2f));
    const EntityId eye = addEye(scene, {0.0f, 2.0f, 5.0f}, {0.0f, 2.0f, 0.0f});

    const Picture frame = screen.shot();
    for (const Panel& panel : panels) {
        const glm::vec3 leftPaint  = seenAt(frame, scene, eye, panel.middle + glm::vec3(-0.6f, 0.0f, 0.0f));
        const glm::vec3 rightPaint = seenAt(frame, scene, eye, panel.middle + glm::vec3(0.6f, 0.0f, 0.0f));
        const glm::vec3 hole       = seenAt(frame, scene, eye, panel.middle);
        const glm::vec3 bare       = seenAt(frame, scene, eye, panel.middle + glm::vec3(-0.9f, 0.9f, 0.0f));
        std::printf("  the %s leaves:\n", panel.name);
        sayColor("  the paint on them, left", leftPaint);
        sayColor("  and right", rightPaint);
        sayColor("  the hole in the box", hole);
        sayColor("  the bare leaves", bare);
        CHECK(reddish(leftPaint));
        CHECK(reddish(rightPaint));
        CHECK(!reddish(hole));
        CHECK(!reddish(bare));
    }
}

TEST("paint behind a tinted pane takes the pane's tint, as what lies behind glass does") {
    // The pane is drawn over the paint, so the paint seen through it is bluer than the paint in the open.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    MaterialAsset tinted;
    tinted.type   = MaterialType::Transparent;
    tinted.albedo = {0.05f, 0.1f, 1.0f, 0.6f};
    const MaterialHandle white = material(r, "test:paint", glm::vec3(1.0f));
    const glm::vec3 behind(-1.5f, 0.0f, 0.0f);
    const glm::vec3 open(1.5f, 0.0f, 0.0f);
    stain(scene, white, behind, {1.0f, 0.05f, 0.05f});
    stain(scene, white, open, {1.0f, 0.05f, 0.05f});
    // Across the eye's line to the paint behind it, clear of the line to the other.
    const glm::vec3 from(0.0f, 3.0f, 6.0f);
    place(scene, shapes.cube, r.add(std::move(tinted), "test:tinted"), glm::mix(from, behind, 2.0f / 3.0f), {1.2f, 1.2f, 0.05f});
    const EntityId eye = addEye(scene, from, glm::vec3(0.0f));

    const Picture frame     = screen.shot();
    const glm::vec3 through = seenAt(frame, scene, eye, behind);
    const glm::vec3 bare    = seenAt(frame, scene, eye, open);
    sayColor("the paint through the pane", through);
    sayColor("the paint in the open", bare);
    CHECK(reddish(bare));
    CHECK(through.z > 2.0f * std::max(bare.z, 1.0f));
}

TEST("a decal gives the surface under it all that its material says") {
    // At night, one lamp, which the middle of the floor mirrors into the eye.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    scene.environment().sky.sunElevation = -30.0f;
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f), 1.0f));
    addLamp(scene, {0.0f, 4.0f, -4.0f}, glm::vec3(1.0f), 40.0f, 20.0f);
    const EntityId eye = addEye(scene, {0.0f, 4.0f, 4.0f}, glm::vec3(0.0f));

    const MaterialHandle glossy = material(r, "test:glossy", glm::vec3(0.3f), 0.2f);
    const MaterialHandle rough  = material(r, "test:rough", glm::vec3(0.3f), 1.0f);
    const EntityId paint = stain(scene, glossy, glm::vec3(0.0f), glm::vec3(1.0f), LandsOn::All, {1.0f, 1.0f, 0.4f});

    // One map tilted along the box's X, on either side of the lamp: toward it on one side, away from it on the other.
    MaterialAsset dent;
    dent.albedo        = {1.0f, 0.05f, 0.05f, 0.0f};
    dent.roughness     = 0.6f;
    dent.normalTexture = texture(r, "test:tilt", 4, TextureUsage::Normal, [](uint32_t, uint32_t) {
        return glm::vec4(0.85f, 0.5f, 0.0f, 0.0f);
    });
    dent.normalScale = 1.4f;
    // The floor as that decal leaves it, in a material of its own.
    MaterialAsset dented = dent;
    dented.albedo = {0.5f, 0.5f, 0.5f, 1.0f};
    const MaterialHandle tilt     = r.add(std::move(dent), "test:dent");
    const MaterialHandle tiltMesh = r.add(std::move(dented), "test:dented");
    const glm::vec3 toward(-4.0f, 0.0f, 0.0f);
    const glm::vec3 away(4.0f, 0.0f, 0.0f);
    const EntityId towardLamp = stain(scene, tilt, toward, glm::vec3(1.0f));
    stain(scene, tilt, away, glm::vec3(1.0f));

    // Red across the first quarter of the map, and blue across the rest; its material repeats and shifts it, on a mesh alone.
    constexpr uint32_t TEXELS = 64;
    MaterialAsset repeated;
    repeated.uvScale       = {4.0f, 4.0f};
    repeated.uvOffset      = {0.5f, 0.0f};
    repeated.albedoTexture = texture(r, "test:quarter", TEXELS, TextureUsage::Color, [](uint32_t x, uint32_t) {
        return x < TEXELS / 4 ? glm::vec4(1.0f, 0.05f, 0.05f, 1.0f) : glm::vec4(0.05f, 0.05f, 1.0f, 1.0f);
    });
    const MaterialHandle quartered = r.add(std::move(repeated), "test:repeated");
    const glm::vec3 onFloor(0.0f, 0.0f, -2.0f);
    const glm::vec3 onSheet(0.0f, 1.0f, 2.0f);
    addSheet(scene, r, shapes, onSheet, {2.0f, 1.2f});
    constexpr float WIDE = 2.0f;
    for (const glm::vec3& at : {onFloor, onSheet}) stain(scene, quartered, at, glm::vec3(1.0f), LandsOn::All, {WIDE, WIDE, 0.4f});

    const std::vector<Picture> frames = screen.shots({[&] {
        scene.get<Decal>(paint).material = rough;
        scene.destroyEntity(towardLamp);
        place(scene, shapes.cube, tiltMesh, toward, {2.0f, 0.01f, 2.0f});
    }});
    REQUIRE(frames.size() == 2u);
    const glm::vec3 shine = seenAt(frames[0], scene, eye, glm::vec3(0.0f));
    const glm::vec3 dull  = seenAt(frames[1], scene, eye, glm::vec3(0.0f));
    sayColor("the glossy decal", shine);
    sayColor("the rough one", dull);
    CHECK(luminance(shine) > 1.5f * luminance(dull));

    const glm::vec3 lit  = seenAt(frames[0], scene, eye, toward);
    const glm::vec3 dark = seenAt(frames[0], scene, eye, away);
    sayColor("turned toward the lamp", lit);
    sayColor("turned away", dark);
    CHECK(luminance(lit) > 2.0f * luminance(dark));
    const glm::vec3 onMesh = seenAt(frames[1], scene, eye, toward);
    sayColor("a mesh of that map", onMesh);
    CHECK_NEAR(luminance(onMesh), luminance(lit), 0.03f * luminance(lit));
    // Its red covers nothing, as its albedo's alpha is 0: the floor's gray shows.
    CHECK(!reddish(lit));

    for (const glm::vec3& at : {onFloor, onSheet}) {
        // The middles of the box's quarters, from the first.
        std::array<glm::length_t, 4> quarters{};
        for (size_t quarter = 0; quarter < quarters.size(); ++quarter) {
            const float across = (static_cast<float>(quarter) + 0.5f) / static_cast<float>(quarters.size()) - 0.5f;
            const glm::vec3 seen = seenAt(frames[0], scene, eye, at + glm::vec3(across * WIDE, 0.0f, 0.0f));
            sayColor(at == onFloor ? "a quarter on the floor" : "a quarter on the sheet", seen);
            quarters[quarter] = strongest(seen);
        }
        CHECK(quarters == std::array<glm::length_t, 4>({0, 2, 2, 2}));
    }
}

TEST("a later decal lies over an earlier one, whatever their materials, and keeps its place when one before both is removed") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    // The blue material is made first, so neither a material's order nor storage's own puts the blue decal on top.
    const MaterialHandle blue = material(r, "test:blue", {0.05f, 0.05f, 1.0f});
    const MaterialHandle red  = material(r, "test:red", {1.0f, 0.05f, 0.05f});
    // On the floor, and on a sheet above it whose decals the floor is out of reach of.
    const glm::vec3 spot(0.0f);
    const glm::vec3 onSheet(0.0f, 1.0f, 2.0f);
    addSheet(scene, r, shapes, onSheet, {2.0f, 1.2f});
    const EntityId first = stain(scene, red, {3.0f, 0.0f, 0.0f}, glm::vec3(1.0f));
    for (const glm::vec3& at : {spot, onSheet}) {
        stain(scene, red, at, glm::vec3(1.0f));
        stain(scene, blue, at, glm::vec3(1.0f));
    }
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 4.0f}, glm::vec3(0.0f));

    const std::vector<Picture> frames = screen.shots({[&] { scene.destroyEntity(first); }});
    REQUIRE(frames.size() == 2u);
    for (const Picture& frame : frames) {
        for (const glm::vec3& at : {spot, onSheet}) {
            const glm::vec3 top = seenAt(frame, scene, eye, at);
            sayColor(at.y > 0.0f ? "the two decals on the sheet" : "the two decals on the floor", top);
            CHECK(top.z > 2.0f * top.x);
        }
    }
}

TEST("a decal changed in sight draws its change the next frame, and decals changed twice out of sight draw as the last change left them once back") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    const MaterialHandle paint = material(r, "test:paint", glm::vec3(1.0f));
    const glm::vec3 RED(1.0f, 0.05f, 0.05f);
    const glm::vec3 GREEN(0.05f, 1.0f, 0.05f);
    const glm::vec3 BLUE(0.05f, 0.05f, 1.0f);
    const glm::vec3 left(-2.0f, 0.0f, 0.0f);
    const glm::vec3 right(2.0f, 0.0f, 0.0f);
    const EntityId first  = stain(scene, paint, left, RED);
    const EntityId second = stain(scene, paint, right, RED);
    const glm::vec3 from(0.0f, 5.0f, 4.0f);
    const EntityId eye = addEye(scene, from, glm::vec3(0.0f));
    const auto look = [&](const glm::vec3& at) {
        const glm::vec3 ahead = glm::normalize(at - from);
        scene.get<Transform>(eye).rotation = glm::quatLookAt(ahead, glm::vec3(0.0f, 1.0f, 0.0f));
    };

    // Seen, then each change made after a frame: in sight, then two while the eye looks at the sky.
    std::vector<glm::length_t> inSight;
    std::vector<glm::length_t> back;
    screen.play(5, [&](int frame) {
        const Picture shot = screen.picture();
        if (frame == 1) {
            scene.get<Decal>(first).color = GREEN;
        } else if (frame == 2) {
            inSight = {strongest(seenAt(shot, scene, eye, left)), strongest(seenAt(shot, scene, eye, right))};
            look(from + glm::vec3(0.0f, 1.0f, -1.0f));
            scene.get<Decal>(first).color = BLUE;
        } else if (frame == 3) {
            scene.get<Decal>(second).color = BLUE;
        } else if (frame == 4) {
            look(glm::vec3(0.0f));
        } else {
            back = {strongest(seenAt(shot, scene, eye, left)), strongest(seenAt(shot, scene, eye, right))};
        }
    });
    REQUIRE(inSight.size() == 2u);
    REQUIRE(back.size() == 2u);
    std::printf("  in sight: %d %d, back: %d %d\n", inSight[0], inSight[1], back[0], back[1]);
    CHECK(inSight[0] == 1);
    CHECK(inSight[1] == 0);
    CHECK(back[0] == 2);
    CHECK(back[1] == 2);
}

TEST("a decal lands from inside its box, as round an eye standing in paint") {
    // Red on the fixed floor, and blue on a sheet that may move, in the box beside the eye's line to the floor: the floor seen through the sheet is red. The box runs far ahead of the eye: its far corners cover less of the view than the sheet, which only its edges cut at the near plane reach.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    scene.get<Mesh>(addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)))).movable = false;
    addSun(scene);
    const glm::vec3 from(0.0f, 1.0f, 3.0f);
    const glm::vec3 onSheet(1.2f, 0.5f, 1.0f);
    addSheet(scene, r, shapes, onSheet, {1.0f, 1.0f});
    const MaterialHandle paint = material(r, "test:paint", glm::vec3(1.0f));
    const glm::vec3 middle(0.0f, 0.5f, 0.5f);
    const glm::vec3 size(3.0f, 8.0f, 3.0f);
    stain(scene, paint, middle, {1.0f, 0.05f, 0.05f}, LandsOn::Scenery, size);
    stain(scene, paint, middle, {0.05f, 0.05f, 1.0f}, LandsOn::Movable, size);
    const EntityId eye = addEye(scene, from, glm::vec3(0.0f));

    const Picture frame   = screen.shot();
    const glm::vec3 floor = seenAt(frame, scene, eye, glm::vec3(0.0f));
    const glm::vec3 sheet = seenAt(frame, scene, eye, onSheet);
    sayColor("the floor in the box", floor);
    sayColor("the sheet in the box", sheet);
    CHECK(reddish(floor));
    CHECK(sheet.z > 2.0f * sheet.x);
}

TEST("a decal lands on scenery, on what moves, or on both, as it is told to") {
    // A fixed wall and a ceiling that may move, facing straight across a level eye. Seen so, one axis of the normal is exactly 0 in the G-buffer, whose signs say what decals land on. One decal reaches both from their corner.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    const MaterialHandle gray = material(r, "test:gray", glm::vec3(0.5f));
    scene.get<Mesh>(place(scene, shapes.cube, gray, {2.5f, 0.0f, -4.0f}, {1.0f, 6.0f, 8.0f})).movable = false;
    place(scene, shapes.cube, gray, {0.0f, 2.5f, -4.0f}, {8.0f, 1.0f, 8.0f});
    addSun(scene);
    const EntityId paint = stain(scene, material(r, "test:paint", glm::vec3(1.0f)), {2.0f, 2.0f, -4.0f}, {1.0f, 0.05f, 0.05f}, LandsOn::Scenery, {2.5f, 2.5f, 3.0f});
    scene.get<Transform>(paint).rotation = glm::quatLookAt(glm::normalize(glm::vec3(1.0f, 1.0f, 0.0f)), glm::vec3(0.0f, 0.0f, -1.0f));
    const EntityId eye = addEye(scene, glm::vec3(0.0f), {0.0f, 0.0f, -1.0f});

    const auto landOn = [&](LandsOn lands) { return [&scene, paint, lands] { scene.get<Decal>(paint).landsOn = lands; }; };
    const std::vector<Picture> frames = screen.shots({landOn(LandsOn::Movable), landOn(LandsOn::All)});
    struct Landing {
        const char* on;
        bool        wall;
        bool        ceiling;
    };
    const std::array<Landing, 3> landings = {{{"scenery", true, false}, {"what moves", false, true}, {"both", true, true}}};
    REQUIRE(frames.size() == landings.size());
    for (size_t shot = 0; shot < frames.size(); ++shot) {
        const glm::vec3 wall    = seenAt(frames[shot], scene, eye, {2.0f, 1.0f, -4.0f});
        const glm::vec3 ceiling = seenAt(frames[shot], scene, eye, {1.0f, 2.0f, -4.0f});
        std::printf("  on %s:\n", landings[shot].on);
        sayColor("  the wall", wall);
        sayColor("  the ceiling", ceiling);
        CHECK(reddish(wall) == landings[shot].wall);
        CHECK(reddish(ceiling) == landings[shot].ceiling);
    }
}

TEST("a frame's decals land past the first words of each cell's bits: the first, one in the second word, and one in the second summary's, on the floor and on a sheet") {
    // The rest are piled where no check looks, all in view so the frame holds every one of them. The floor takes its row from the box draw, the sheet its own from the cells.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    addSheet(scene, r, shapes, {0.0f, 1.0f, 2.0f}, {6.0f, 1.2f});
    const MaterialHandle white = material(r, "test:paint", glm::vec3(1.0f));
    struct Marked {
        size_t    at;
        glm::vec3 spot;
        glm::vec3 color;
    };
    const Marked MARKED[] = {
        {0, {-2.0f, 0.0f, 0.0f}, {1.0f, 0.05f, 0.05f}},
        {1, {-2.0f, 1.0f, 2.0f}, {1.0f, 0.05f, 0.05f}},
        {40, {0.0f, 0.0f, 0.0f}, {0.05f, 1.0f, 0.05f}},
        {41, {0.0f, 1.0f, 2.0f}, {0.05f, 1.0f, 0.05f}},
        {1050, {2.0f, 0.0f, 0.0f}, {0.05f, 0.05f, 1.0f}},
        {1051, {2.0f, 1.0f, 2.0f}, {0.05f, 0.05f, 1.0f}},
    };
    constexpr size_t DECALS = 1100;
    const glm::vec3 pile(0.0f, 0.0f, -2.5f);
    size_t next = 0;
    for (size_t i = 0; i < DECALS; ++i) {
        const bool marked = next < std::size(MARKED) && MARKED[next].at == i;
        stain(scene, white, marked ? MARKED[next].spot : pile, marked ? MARKED[next].color : glm::vec3(1.0f), LandsOn::All, {1.0f, 1.0f, 0.4f});
        if (marked) ++next;
    }
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 4.0f}, glm::vec3(0.0f));

    const Picture frame = screen.shot();
    // Bare between the first two of each row.
    const glm::vec3 bareFloor = seenAt(frame, scene, eye, {-1.0f, 0.0f, 0.0f});
    const glm::vec3 bareSheet = seenAt(frame, scene, eye, {-1.0f, 1.0f, 2.0f});
    sayColor("the floor bare", bareFloor);
    sayColor("the sheet bare", bareSheet);
    const auto shareOf = [](const glm::vec3& color) { return color / std::max(color.x + color.y + color.z, 1.0f); };
    for (const Marked& one : MARKED) {
        const bool onSheet   = one.spot.y > 0.0f;
        const glm::vec3 seen = seenAt(frame, scene, eye, one.spot);
        sayColor(("decal " + std::to_string(one.at) + (onSheet ? " on the sheet" : " on the floor")).c_str(), seen);
        // Its color's channel is the strongest there, and takes more of it than on the bare surface.
        const glm::length_t own = strongest(one.color);
        CHECK(strongest(seen) == own);
        CHECK(shareOf(seen)[own] > shareOf(onSheet ? bareSheet : bareFloor)[own]);
    }
}

TEST("a decal looks the same on a see-through surface as on an opaque one, its color, roughness and normal alike, its maps filtered alike, with MSAA and without") {
    // Two slabs of one color and roughness side by side, one opaque, one see-through yet wholly opaque; the same decal on each. Nothing else lights the opaque one, so the two are lit alike. Its color map is a checker far finer than a pixel, which each path blurs to its mean only with the screen's steps across the surface.
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    RenderSettings plain = screen.graphics().settings();
    plain.gtao = false;
    plain.ssr  = false;
    screen.graphics().set(plain);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.2f)));
    addSun(scene);
    const MaterialHandle opaque = material(r, "test:opaque", glm::vec3(0.5f), 0.8f);
    MaterialAsset clear;
    clear.type      = MaterialType::Transparent;
    clear.albedo    = {0.5f, 0.5f, 0.5f, 1.0f};
    clear.roughness = 0.8f;
    const MaterialHandle seeThrough = r.add(std::move(clear), "test:see_through");
    MaterialAsset dent;
    dent.albedo        = {1.0f, 0.3f, 0.1f, 0.7f};
    dent.roughness     = 0.15f;
    dent.metallic      = 0.5f;
    dent.albedoTexture = texture(r, "test:fine", 256, TextureUsage::Color, [](uint32_t x, uint32_t y) {
        return (x + y) % 2 == 0 ? glm::vec4(1.0f) : glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    });
    // Tilted along the box's y alone, which the two slabs, mirrored across the eye's plane, see alike.
    dent.normalTexture = texture(r, "test:tilt", 4, TextureUsage::Normal, [](uint32_t, uint32_t) {
        return glm::vec4(0.5f, 0.75f, 0.0f, 0.0f);
    });
    const MaterialHandle paint = r.add(std::move(dent), "test:dent");
    const glm::vec3 left(-1.2f, 0.5f, 0.0f);
    const glm::vec3 right(1.2f, 0.5f, 0.0f);
    place(scene, shapes.cube, opaque, left - glm::vec3(0.0f, 0.25f, 0.0f), {2.0f, 0.5f, 2.0f});
    place(scene, shapes.cube, seeThrough, right - glm::vec3(0.0f, 0.25f, 0.0f), {2.0f, 0.5f, 2.0f});
    for (const glm::vec3& at : {left, right}) stain(scene, paint, at, glm::vec3(1.0f), LandsOn::All, {1.2f, 1.2f, 0.4f});
    // The two triangles of a slab's top meet along a line through its middle. Mesa's software renderer reads no buffer for a pixel past a triangle's edge, so it shades the pixels along that line differently. The spots measured lie beside that line.
    const glm::vec3 onLeft    = left - glm::vec3(0.3f, 0.0f, 0.0f);
    const glm::vec3 onRight   = right + glm::vec3(0.3f, 0.0f, 0.0f);
    const glm::vec3 bareLeft  = left + glm::vec3(0.0f, 0.0f, 0.8f);
    const glm::vec3 bareRight = right + glm::vec3(0.0f, 0.0f, 0.8f);
    const EntityId eye = addEye(scene, {0.0f, 4.0f, 4.0f}, {0.0f, 0.5f, 0.0f});

    const std::vector<Picture> frames = screen.shots({[&] {
        RenderSettings single = screen.graphics().settings();
        single.msaaSamples = 1;
        screen.graphics().set(single);
    }});
    REQUIRE(frames.size() == 2u);
    const char* SAMPLES[] = {"with MSAA", "without"};
    for (size_t shot = 0; shot < frames.size(); ++shot) {
        const glm::vec3 onOpaque = seenAt(frames[shot], scene, eye, onLeft);
        const glm::vec3 onClear  = seenAt(frames[shot], scene, eye, onRight);
        const glm::vec3 bare     = seenAt(frames[shot], scene, eye, bareLeft);
        std::printf("  %s:\n", SAMPLES[shot]);
        sayColor("  the decal on the opaque slab", onOpaque);
        sayColor("  on the see-through one", onClear);
        sayColor("  the opaque slab bare", bare);
        sayColor("  the see-through one bare", seenAt(frames[shot], scene, eye, bareRight));
        const float spreadOpaque = spreadAt(frames[shot], scene, eye, onLeft);
        const float spreadClear  = spreadAt(frames[shot], scene, eye, onRight);
        std::printf("    the pixels stray %.1f on the opaque slab, %.1f on the see-through one\n", static_cast<double>(spreadOpaque), static_cast<double>(spreadClear));
        // Alike, beside what the decal does to its slab; its grain alike to within a step of the 8-bit picture.
        const float decalDoes = glm::length(onOpaque - bare);
        CHECK(glm::length(onOpaque - onClear) < 0.1f * decalDoes);
        CHECK(std::abs(spreadOpaque - spreadClear) < 1.0f);
    }
}

TEST("a decal whose normals change within a pixel lies on the floor without grain") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.3f)));
    addSun(scene);
    MaterialAsset rough;
    rough.albedo        = glm::vec4(0.6f, 0.6f, 0.6f, 1.0f);
    rough.roughness     = 0.8f;
    // Tilted one way and the other by turns, which is flat on average.
    rough.normalTexture = texture(r, "test:rough", 256, TextureUsage::Normal, [](uint32_t x, uint32_t y) {
        return glm::vec4((x + y) % 2 == 0 ? 0.9f : 0.1f, 0.5f, 0.0f, 0.0f);
    });
    stain(scene, r.add(std::move(rough), "test:rough_paint"), glm::vec3(0.0f), glm::vec3(1.0f));
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 5.0f}, {0.0f, 0.0f, 0.0f});

    const float grain = spreadAt(screen.shot(), scene, eye, {0.3f, 0.0f, 0.2f});
    std::printf("  the pixels stray %.1f\n", static_cast<double>(grain));
    CHECK(grain < 1.0f);
}

TEST("a decal whose map cannot load shows the missing-texture checker") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    MaterialAsset broken;
    broken.albedoTexture = r.add(TextureAsset{}, "test:none");
    stain(scene, r.add(std::move(broken), "test:broken"), glm::vec3(0.0f), glm::vec3(1.0f));
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 4.0f}, glm::vec3(0.0f));

    // Several of its squares, magenta and black by turns.
    const Picture frame  = screen.shot();
    const glm::vec3 seen = frame.mean(Rect::around(pixelOf(scene, eye, glm::vec3(0.0f)), 10));
    sayColor("the decal", seen);
    CHECK(seen.x > 2.0f * seen.y);
    CHECK(seen.z > 2.0f * seen.y);
}

TEST("a decal lays nothing while a map of its material is still decoding, its color in, and lands whole once that map is in too") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);
    addFloor(scene, shapes, material(r, "test:floor", glm::vec3(0.5f)));
    addSun(scene);
    const EntityId eye = addEye(scene, {0.0f, 5.0f, 4.0f}, glm::vec3(0.0f));
    const auto all = [](const glm::vec4& texel) { return [texel](uint32_t, uint32_t) { return texel; }; };

    constexpr int MOST_FRAMES = 200;  // It only stops a hang.
    TextureHandle  bumps;
    MaterialHandle splat;
    Picture decoding;
    Picture whole;
    screen.play(MOST_FRAMES, [&](int frame) {
        if (frame == 1) {
            bumps = texture(r, "test:bumps", 4, TextureUsage::Normal, all(glm::vec4(0.5f)));
            r.edit(bumps).loading = true;
            MaterialAsset paint;
            paint.albedoTexture = texture(r, "test:red", 4, TextureUsage::Color, all({1.0f, 0.05f, 0.05f, 1.0f}));
            paint.normalTexture = bumps;
            splat = r.add(std::move(paint), "test:splat");
            stain(scene, splat, glm::vec3(0.0f), glm::vec3(1.0f));
            return;
        }
        if (!decoding.rgb.empty()) {
            whole = screen.picture();
            screen.finish();
            return;
        }
        const GLAssetMirror& mirror = screen.gl().mirror();
        const std::optional<uint32_t> layer = mirror.decalLayerOf(splat);
        if (!layer || !mirror.decalMaps().mapsAt(*layer).albedo) return;
        decoding = screen.picture();
        r.edit(bumps).loading = false;
        r.commit(bumps);
        screen.freezeUntilReady();
    });
    REQUIRE(!whole.rgb.empty());
    const glm::vec3 before = seenAt(decoding, scene, eye, glm::vec3(0.0f));
    const glm::vec3 after  = seenAt(whole, scene, eye, glm::vec3(0.0f));
    sayColor("with its bumps decoding", before);
    sayColor("with all of it in", after);
    CHECK(!reddish(before));
    CHECK(reddish(after));
}
