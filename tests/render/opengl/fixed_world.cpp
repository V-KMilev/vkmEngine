// GLFixedWorld's digests, by which each bake is taken again: what moves them, and when a region and what shades it are up.

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

#include <glm/glm.hpp>

#include "asset/gl_asset_mirror.h"
#include "base/math/aabb.h"
#include "io/asset/engine_assets.h"
#include "offline/gl_fixed_world.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_view.h"

#include "harness/check.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using Reads = GLFixedWorld::Reads;

// `looks` is the digest the volume and the probes read, `cuts` the one the lightmaps and the captures' sun read.
struct Moved {
    bool looks = false;
    bool cuts  = false;

    bool operator==(const Moved& other) const { return looks == other.looks && cuts == other.cuts; }
};

constexpr Moved NOTHING{false, false};
constexpr Moved LOOKS{true, false};
constexpr Moved BOTH{true, true};

struct Digested : Stage {
    ListedWorld  world;
    GLFixedWorld fixed;
    Math::AABB   region{glm::vec3(-20.0f), glm::vec3(20.0f)};  // around every object
    uint64_t     looks = 0;
    uint64_t     cuts  = 0;
    bool         right = true;  // whether each frame's digests matched a fresh one's, and the region's moved with the whole's

    Moved follow() {
        // A layered material's arrays are filled once its layers' maps are up.
        for (int frame = 0; frame < 3; ++frame) raise(mirror, resources);
        const uint64_t partLooks = fixed.digest(region, Reads::Looks);
        const uint64_t partCuts  = fixed.digest(region, Reads::Cuts);
        fixed.follow(world.objects, mirror);
        GLFixedWorld fresh;
        fresh.follow(world.objects, mirror);
        for (const Reads reads : {Reads::Looks, Reads::Cuts}) {
            right = right && fixed.digest(reads) == fresh.digest(reads);
            right = right && fixed.digest(region, reads) == fresh.digest(region, reads);
        }
        const Moved moved{fixed.digest(Reads::Looks) != looks, fixed.digest(Reads::Cuts) != cuts};
        const Moved part{fixed.digest(region, Reads::Looks) != partLooks, fixed.digest(region, Reads::Cuts) != partCuts};
        right = right && moved == part;
        looks = fixed.digest(Reads::Looks);
        cuts  = fixed.digest(Reads::Cuts);
        return moved;
    }

    template <typename Handle, typename Change>
    Moved after(const Handle& asset, const Change& change) {
        world.next();
        edit(asset, change);
        return follow();
    }

    template <typename Change>
    Moved afterObject(uint32_t o, const Change& change) {
        change();
        world.next({o});
        return follow();
    }
};

void paint(TextureAsset& map) {
    map.pixelData[0] = static_cast<uint8_t>(map.pixelData[0] ^ 0x40u);
}

TextureHandle white(ResourceManager& resources, const std::string& name) {
    return texture(resources, name, 4, TextureUsage::Color, [](uint32_t, uint32_t) { return glm::vec4(1.0f); });
}

} // namespace

TEST("a bake is due again when a fixed thing that it shows changes, and for nothing else") {
    Digested d;
    ResourceManager& r = d.resources;
    const TextureHandle albedo  = white(r, "test:albedo");
    const TextureHandle holes   = white(r, "test:holes");
    const TextureHandle moss    = white(r, "test:moss");
    const TextureHandle weights = white(r, "test:weights");
    const MaterialHandle wall = material(r, "test:wall", glm::vec3(0.5f));
    r.edit(wall).albedoTexture = albedo;
    const MaterialHandle leaves = d.cut("test:leaves", holes);
    const MaterialHandle ground = material(r, "test:ground", glm::vec3(0.3f));
    r.edit(ground).albedoTexture = moss;
    MaterialAsset blend;
    blend.layers[0]    = ground;
    blend.layers[1]    = ground;
    blend.layerWeights = weights;
    const MaterialHandle layered = r.add(std::move(blend), "test:layered");
    const MeshHandle level = r.add(engineShape(EngineShapes::SPHERE), "test:level");
    const Listed crate{d.shapes.cube, wall, true};
    d.world.add(crate);
    d.world.add({d.shapes.cube, leaves, true});
    d.world.add({d.shapes.cube, layered, true});
    const uint32_t mover = d.world.add({d.shapes.sphere, d.leaf});
    // The world before this one, whose cull counted its changes from the same start.
    const ListedWorld before(2, {d.shapes.sphere, d.solid, true});
    REQUIRE(before.objects.fixedSerial == d.world.objects.fixedSerial);
    d.fixed.follow(before.objects, d.mirror);
    d.follow();
    CHECK(d.right);

    // The first object changed and put back, which brings the old digests back.
    RenderObjects& objects = d.world.objects;
    const glm::vec3 home(objects.models[0][3]);
    const uint64_t key   = objects.keys[0];
    const uint64_t looks = d.looks;
    const uint64_t cuts  = d.cuts;
    const auto asItWas = [&] {
        d.world.set(0, crate);
        d.world.move(0, home);
        objects.draws[0].water = 0;
        objects.draws[0].color = glm::vec3(1.0f);
        objects.keys[0]        = key;
    };
    struct Change {
        const char*           what;
        std::function<void()> make;
    };
    const Change changes[] = {
        {"another mesh", [&] { d.world.set(0, {d.shapes.sphere, wall, true}); }},
        {"another material", [&] { d.world.set(0, {d.shapes.cube, d.leaf, true}); }},
        {"casting no more", [&] { d.world.set(0, {d.shapes.cube, wall, true, false}); }},
        {"made movable", [&] { d.world.set(0, {d.shapes.cube, wall}); }},
        {"moved", [&] { d.world.move(0, home + glm::vec3(0.0f, 1.0f, 0.0f)); }},
        {"made water", [&] { d.world.set(0, crate); objects.draws[0].water = 1; }},
        {"another object in its place", [&] { d.world.set(0, crate); objects.keys[0] = key + 100; }},
    };
    for (const auto& [what, make] : changes) {
        std::printf("  %s\n", what);
        CHECK(d.afterObject(0, make) == BOTH);
        CHECK(d.afterObject(0, asItWas) == BOTH);
        CHECK(d.looks == looks);
        CHECK(d.cuts == cuts);
    }
    CHECK(d.afterObject(0, [&] { d.world.set(0, crate); objects.draws[0].color = {1.0f, 0.1f, 0.1f}; }) == LOOKS);
    CHECK(d.afterObject(0, asItWas) == LOOKS);
    CHECK(d.looks == looks);

    // What only moves, and the level of detail that the eye picks, are in no bake.
    CHECK(d.afterObject(mover, [&] { d.world.set(mover, {d.shapes.sphere, d.solid}); }) == NOTHING);
    d.world.move(mover, {0.0f, 3.0f, 0.0f});
    d.world.next({}, {mover});
    CHECK(d.follow() == NOTHING);
    CHECK(d.afterObject(0, [&] { d.world.drawLevel(0, level); }) == NOTHING);
    CHECK(d.after(d.solid, [](MaterialAsset& look) { look.albedo.x = 0.9f; }) == NOTHING);
    CHECK(d.after(d.shapes.sphere, [](MeshAsset&) {}) == NOTHING);
    CHECK(d.after(level, [](MeshAsset&) {}) == NOTHING);
    CHECK(d.after(d.frond, [](MaterialAsset&) {}) == NOTHING);

    CHECK(d.after(wall, [](MaterialAsset& look) { look.roughness = 0.1f; }) == LOOKS);
    CHECK(d.after(wall, [](MaterialAsset& look) { look.albedo.x = 0.1f; }) == LOOKS);
    CHECK(d.after(albedo, paint) == LOOKS);
    CHECK(d.after(leaves, [](MaterialAsset& look) { look.albedo.x = 0.1f; }) == LOOKS);
    CHECK(d.after(leaves, [](MaterialAsset& look) { look.alphaCutoff = 0.25f; }) == BOTH);
    CHECK(d.after(holes, paint) == BOTH);
    CHECK(d.after(ground, [](MaterialAsset& look) { look.albedo.x = 0.9f; }) == LOOKS);
    CHECK(d.after(moss, paint) == LOOKS);
    CHECK(d.after(weights, paint) == LOOKS);
    CHECK(d.after(d.shapes.cube, [](MeshAsset&) {}) == BOTH);
    // Transparent: it cuts no shadow, and a bake lets light through.
    CHECK(d.after(wall, [](MaterialAsset& look) { look.type = MaterialType::Transparent; look.albedoTexture = {}; }) == BOTH);
    CHECK(d.right);
}

TEST("a bake is due again for a change in its region or between that and the sun, and for none elsewhere") {
    Digested d;
    // Those in and past the region cast nothing, so the tower alone shades it.
    const uint32_t inside  = d.world.add({d.shapes.cube, d.solid, true, false});
    const uint32_t beyond  = d.world.add({d.shapes.cube, d.frond, true, false});
    const uint32_t tower   = d.world.add({d.shapes.cube, d.leaf, true});
    const uint32_t beside  = d.world.add({d.shapes.cube, d.frond, true});
    const uint32_t beneath = d.world.add({d.shapes.cube, d.frond, true});
    const uint32_t mover   = d.world.add({d.shapes.cube, d.frond});
    // The tower and the one beneath stand up and down the sun's ray through the region's middle.
    const glm::vec3 sun(0.3f, -1.0f, 0.2f);
    d.world.move(inside, glm::vec3(0.0f));
    d.world.move(beyond, {40.0f, 0.0f, 0.0f});
    d.world.move(tower, {-12.0f, 40.0f, -8.0f});
    d.world.move(beside, {40.0f, 40.0f, 0.0f});
    d.world.move(beneath, {12.0f, -40.0f, 8.0f});
    d.world.move(mover, {-9.0f, 30.0f, -6.0f});
    d.fixed.follow(d.world.objects, d.mirror);

    const Math::AABB room{glm::vec3(-5.0f), glm::vec3(5.0f)};
    uint64_t part  = d.fixed.digest(room, Reads::Looks);
    uint64_t shade = d.fixed.shadeDigest(room, sun);
    REQUIRE(shade != 0u);
    CHECK(d.fixed.shadeDigest(room, {-1.0f, -1.0f, 0.0f}) != 0u);
    CHECK(d.fixed.shadeDigest(room, {-1.0f, -1.0f, 0.0f}) != shade);
    CHECK(d.fixed.shadeDigest(room, {0.0f, -1.0f, 0.0f}) == 0u);
    CHECK(d.fixed.shadeDigest(room, glm::vec3(0.0f)) == 0u);

    enum class Due { None, Region, Shade, Both };
    const auto due = [&] {
        d.fixed.follow(d.world.objects, d.mirror);
        GLFixedWorld fresh;
        fresh.follow(d.world.objects, d.mirror);
        CHECK(d.fixed.digest(room, Reads::Looks) == fresh.digest(room, Reads::Looks));
        CHECK(d.fixed.shadeDigest(room, sun) == fresh.shadeDigest(room, sun));
        const bool region = std::exchange(part, d.fixed.digest(room, Reads::Looks)) != part;
        const bool shaded = std::exchange(shade, d.fixed.shadeDigest(room, sun)) != shade;
        if (region) return shaded ? Due::Both : Due::Region;
        return shaded ? Due::Shade : Due::None;
    };
    const auto afterEdit = [&](const MaterialHandle& look, const auto& change) {
        d.edit(look, change);
        d.world.next();
        return due();
    };
    const auto afterMove = [&](uint32_t o, const glm::vec3& to) {
        d.world.move(o, to);
        d.world.next({o});
        return due();
    };
    const auto redden = [](MaterialAsset& look) { look.albedo.x = 0.1f; };

    CHECK(afterEdit(d.solid, redden) == Due::Region);
    CHECK(afterEdit(d.frond, redden) == Due::None);
    CHECK(afterEdit(d.leaf, redden) == Due::None);
    CHECK(afterEdit(d.leaf, [](MaterialAsset& look) { look.alphaCutoff = 0.25f; }) == Due::Shade);

    CHECK(afterMove(beyond, {50.0f, 0.0f, 0.0f}) == Due::None);
    // Its box just meets the region's side, then no more.
    CHECK(afterMove(beyond, {7.0f, 0.0f, 0.0f}) == Due::Region);
    CHECK(afterMove(beyond, {7.1f, 0.0f, 0.0f}) == Due::Region);

    CHECK(afterMove(beside, {41.0f, 40.0f, 0.0f}) == Due::None);
    CHECK(afterMove(beneath, {13.0f, -40.0f, 8.0f}) == Due::None);
    d.world.move(mover, {-9.0f, 31.0f, -6.0f});
    d.world.next({}, {mover});
    CHECK(due() == Due::None);
    CHECK(afterMove(tower, {-13.0f, 40.0f, -8.0f}) == Due::Shade);
    CHECK(afterMove(tower, {-40.0f, 40.0f, -8.0f}) == Due::Shade);
    CHECK(shade == 0u);
    CHECK(afterMove(tower, {-12.0f, 40.0f, -8.0f}) == Due::Shade);
    d.world.set(tower, {d.shapes.cube, d.leaf, true, false});
    d.world.next({tower});
    CHECK(due() == Due::Shade);
    CHECK(shade == 0u);
}

TEST("a region that the old copy of a replaced mesh reaches holds it until the new one is up, and is another from then on, so that what was made from the region is made again") {
    Digested d;
    const auto shaped = [](const glm::vec3& size) {
        MeshAsset made = engineShape(EngineShapes::CUBE);
        for (auto& vertex : made.vertices) vertex.position *= size;
        made.computeAndSetBounds();
        return made;
    };
    const MeshHandle ground = d.resources.add(shaped(glm::vec3(8.0f)), "test:ground");
    const uint32_t dug = d.world.add({ground, d.solid, true});
    const auto stand = [&] {
        d.world.move(dug, glm::vec3(0.0f), 0.5f);
        d.world.objects.bounds[dug] = d.resources.get(ground).bounds;
        d.world.next({dug});
    };
    stand();
    raise(d.mirror, d.resources);
    d.fixed.follow(d.world.objects, d.mirror);
    const Math::AABB beside{glm::vec3(2.0f), glm::vec3(5.0f)};
    const uint64_t held = d.fixed.digest(beside, Reads::Cuts);
    REQUIRE(held != 0u);

    d.resources.edit(ground) = shaped(glm::vec3(1.0f));
    d.resources.commit(ground);
    stand();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.digest(beside, Reads::Cuts) == held);

    raise(d.mirror, d.resources);
    d.world.next();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.digest(beside, Reads::Cuts) == 0u);

    d.resources.edit(ground) = shaped(glm::vec3(8.0f));
    d.resources.commit(ground);
    stand();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.digest(beside, Reads::Cuts) != 0u);
}

TEST("a bake waits for what is still coming in its region and between that and the sun, and for nothing elsewhere") {
    Digested d;
    const MeshHandle late = d.resources.add(engineShape(EngineShapes::CUBE), "test:late");
    const uint32_t here   = d.world.add({d.shapes.cube, d.solid, true});
    const uint32_t there  = d.world.add({late, d.solid, true, false});
    const uint32_t tower  = d.world.add({late, d.solid, true});
    // Up the sun's ray through the first region's middle.
    const glm::vec3 sun(0.3f, -1.0f, 0.2f);
    d.world.move(here, glm::vec3(0.0f));
    d.world.move(there, {40.0f, 0.0f, 0.0f});
    d.world.move(tower, {-12.0f, 40.0f, -8.0f});
    d.world.next({here, there, tower});
    const Math::AABB byHere{glm::vec3(-5.0f), glm::vec3(5.0f)};
    const Math::AABB byThere{{35.0f, -5.0f, -5.0f}, {45.0f, 5.0f, 5.0f}};

    // Queued, and nothing of it up.
    d.mirror.sync(RenderView{}, d.resources);
    d.mirror.endFrame();
    REQUIRE(d.mirror.isComing(late));
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isUp(byHere));
    CHECK(!d.fixed.isUp(byThere));
    CHECK(!d.fixed.isUp());
    CHECK(!d.fixed.isShadeUp(byHere, sun));
    CHECK(d.fixed.isShadeUp(byThere, sun));
    CHECK(d.fixed.isShadeUp(byHere, glm::vec3(0.0f)));

    raise(d.mirror, d.resources);
    d.world.next();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isUp(byThere));
    CHECK(d.fixed.isUp());
    CHECK(d.fixed.isShadeUp(byHere, sun));

    // A queued mesh enters the followed world and is removed before it is up.
    const MeshHandle lost = d.resources.add(engineShape(EngineShapes::SPHERE), "test:lost");
    d.world.set(there, {lost, d.solid, true});
    d.world.next({there});
    d.mirror.sync(RenderView{}, d.resources);
    d.mirror.endFrame();
    REQUIRE(d.mirror.isComing(lost));
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(!d.fixed.isUp());
    d.resources.remove(lost);
    d.mirror.sync(RenderView{}, d.resources);
    d.mirror.endFrame();
    d.world.next();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isUp());
}
