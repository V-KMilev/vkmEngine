// GLFixedWorld's digests, by which each bake is taken again: what moves them, and when a region and what shades it are up.

#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "asset/gl_asset_mirror.h"
#include "base/math/aabb.h"
#include "engine_defaults.h"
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

TEST("an edit of what a fixed mesh is drawn with moves the digest of each bake that shows it, and no other: a texture's and a layer's too, and only what cuts a shadow moves the bakes of shadows") {
    Digested d;
    ResourceManager& r = d.resources;
    const TextureHandle albedo  = white(r, "test:albedo");
    const TextureHandle holes   = white(r, "test:holes");
    const TextureHandle moss    = white(r, "test:moss");
    const TextureHandle weights = white(r, "test:weights");
    const MaterialHandle wall   = material(r, "test:wall", glm::vec3(0.5f));
    r.edit(wall).albedoTexture = albedo;
    const MaterialHandle leaves = d.cut("test:leaves", holes);
    const MaterialHandle ground = material(r, "test:ground", glm::vec3(0.3f));
    r.edit(ground).albedoTexture = moss;
    MaterialAsset blend;
    blend.layers[0]    = ground;
    blend.layers[1]    = ground;
    blend.layerWeights = weights;
    const MaterialHandle layered = r.add(std::move(blend), "test:layered");
    const MeshHandle level       = r.add(engineShape(EngineDefaults::Shapes::SPHERE), "test:level");
    d.world.add({d.shapes.cube, wall, true});
    d.world.add({d.shapes.cube, leaves, true});
    d.world.add({d.shapes.cube, layered, true});
    // A mover with its own mesh and material, and a level of detail the eye picked for a fixed one.
    d.world.add({d.shapes.sphere, d.solid});
    d.world.drawLevel(0, level);
    d.follow();

    CHECK(d.after(d.frond, [](MaterialAsset&) {}) == NOTHING);
    CHECK(d.after(wall, [](MaterialAsset& look) { look.roughness = 0.1f; }) == LOOKS);
    CHECK(d.after(wall, [](MaterialAsset& look) { look.albedo.r = 0.1f; }) == LOOKS);
    CHECK(d.after(albedo, paint) == LOOKS);
    CHECK(d.after(leaves, [](MaterialAsset& look) { look.albedo.r = 0.1f; }) == LOOKS);
    CHECK(d.after(leaves, [](MaterialAsset& look) { look.alphaCutoff = 0.25f; }) == BOTH);
    CHECK(d.after(holes, paint) == BOTH);
    CHECK(d.after(ground, [](MaterialAsset& look) { look.albedo.r = 0.9f; }) == LOOKS);
    CHECK(d.after(moss, paint) == LOOKS);
    CHECK(d.after(weights, paint) == LOOKS);
    CHECK(d.after(d.shapes.cube, [](MeshAsset&) {}) == BOTH);
    // What only moves, and a level the eye picked, are in no bake.
    CHECK(d.after(d.solid, [](MaterialAsset& look) { look.albedo.r = 0.9f; }) == NOTHING);
    CHECK(d.after(d.shapes.sphere, [](MeshAsset&) {}) == NOTHING);
    CHECK(d.after(level, [](MeshAsset&) {}) == NOTHING);
    // Transparent: it cuts no shadow, and a bake lets light through.
    CHECK(d.after(wall, [](MaterialAsset& look) { look.type = MaterialType::Transparent; look.albedoTexture = {}; }) == BOTH);
    CHECK(d.right);
}

TEST("a change of a fixed object moves every bake's digest and its undoing brings the old one back, and a level of detail or an object that may move leaves them") {
    Digested d;
    const Listed crate{d.shapes.cube, d.solid, true};
    for (int o = 0; o < 3; ++o) d.world.add(crate);
    const uint32_t mover = d.world.add({d.shapes.sphere, d.leaf});
    d.follow();
    const uint64_t looks = d.looks;
    const uint64_t cuts  = d.cuts;

    RenderObjects& objects = d.world.objects;
    const glm::vec3 home(objects.models[1][3]);
    const uint64_t key = objects.keys[1];
    const auto bothWays = [&](const char* what, const auto& change, const auto& undo) {
        const bool moved = d.afterObject(1, change) == BOTH;
        const bool back  = d.afterObject(1, undo) == BOTH && d.looks == looks && d.cuts == cuts;
        if (!moved || !back) std::printf("  %s: %s\n", what, moved ? "its undoing is seen otherwise" : "not seen");
        return moved && back;
    };
    const auto asItWas = [&] { d.world.set(1, crate); };
    CHECK(bothWays("another mesh", [&] { d.world.set(1, {d.shapes.sphere, d.solid, true}); }, asItWas));
    CHECK(bothWays("another material", [&] { d.world.set(1, {d.shapes.cube, d.leaf, true}); }, asItWas));
    CHECK(bothWays("casting no more", [&] { d.world.set(1, {d.shapes.cube, d.solid, true, false}); }, asItWas));
    CHECK(bothWays("made movable", [&] { d.world.set(1, {d.shapes.cube, d.solid}); }, asItWas));
    CHECK(bothWays("moved", [&] { d.world.move(1, home + glm::vec3(0.0f, 1.0f, 0.0f)); }, [&] { d.world.move(1, home); }));
    CHECK(bothWays(
        "made water",
        [&] { d.world.set(1, crate); objects.draws[1].water = 1; },
        [&] { d.world.set(1, crate); objects.draws[1].water = 0; }
    ));
    CHECK(bothWays(
        "another object in its place",
        [&] { d.world.set(1, crate); objects.keys[1] = key + 100; },
        [&] { d.world.set(1, crate); objects.keys[1] = key; }
    ));

    CHECK(d.afterObject(1, [&] { d.world.drawLevel(1, d.shapes.sphere); }) == NOTHING);
    CHECK(d.afterObject(mover, [&] { d.world.set(mover, {d.shapes.cube, d.solid}); }) == NOTHING);
    d.world.move(mover, {0.0f, 3.0f, 0.0f});
    d.world.next({}, {mover});
    CHECK(d.follow() == NOTHING);
    CHECK(d.right);
}

TEST("a region's digest is of the fixed meshes whose boxes meet it: one changed past it, or a material worn only there, moves the whole's alone") {
    Digested d;
    const uint32_t inside = d.world.add({d.shapes.cube, d.solid, true});
    const uint32_t beyond = d.world.add({d.shapes.cube, d.leaf, true});
    d.world.move(inside, glm::vec3(0.0f));
    d.world.move(beyond, {40.0f, 0.0f, 0.0f});
    d.world.next({inside, beyond});
    d.fixed.follow(d.world.objects, d.mirror);
    const Math::AABB room{glm::vec3(-5.0f), glm::vec3(5.0f)};
    uint64_t part  = d.fixed.digest(room, Reads::Looks);
    uint64_t whole = d.fixed.digest(Reads::Looks);
    const auto moved = [&] {
        d.fixed.follow(d.world.objects, d.mirror);
        const bool partMoved  = d.fixed.digest(room, Reads::Looks) != part;
        const bool wholeMoved = d.fixed.digest(Reads::Looks) != whole;
        part  = d.fixed.digest(room, Reads::Looks);
        whole = d.fixed.digest(Reads::Looks);
        CHECK(wholeMoved);
        return partMoved;
    };

    d.edit(d.leaf, [](MaterialAsset& look) { look.albedo.r = 0.1f; });
    d.world.next();
    CHECK(!moved());
    d.edit(d.solid, [](MaterialAsset& look) { look.albedo.r = 0.1f; });
    d.world.next();
    CHECK(moved());

    d.world.move(beyond, {50.0f, 0.0f, 0.0f});
    d.world.next({beyond});
    CHECK(!moved());
    // Its box just meets the region's side, then no more.
    d.world.move(beyond, {7.0f, 0.0f, 0.0f});
    d.world.next({beyond});
    CHECK(moved());
    d.world.move(beyond, {7.1f, 0.0f, 0.0f});
    d.world.next({beyond});
    CHECK(moved());
}

TEST("a region that the old copy of a replaced mesh reaches holds it until the new one is up, and is another from then on, so that what was made from the region is made again") {
    Digested d;
    const auto shaped = [](const glm::vec3& size) {
        MeshAsset made = engineShape(EngineDefaults::Shapes::CUBE);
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

TEST("a region is up once nothing its fixed meshes are drawn with is still coming, whatever comes elsewhere") {
    Digested d;
    const MeshHandle late = d.resources.add(engineShape(EngineDefaults::Shapes::CUBE), "test:late");
    const uint32_t here  = d.world.add({d.shapes.cube, d.solid, true});
    const uint32_t there = d.world.add({late, d.solid, true});
    d.world.move(here, glm::vec3(0.0f));
    d.world.move(there, {40.0f, 0.0f, 0.0f});
    d.world.next({here, there});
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

    raise(d.mirror, d.resources);
    d.world.next();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isUp(byThere));
    CHECK(d.fixed.isUp());

    // A queued mesh enters the followed world and is removed before it is up.
    const MeshHandle lost = d.resources.add(engineShape(EngineDefaults::Shapes::SPHERE), "test:lost");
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

TEST("what shades a region is the fixed casters between it and the sun, however far: its digest moves as one moves, is cut otherwise or goes, and not for a color, for one beside or beneath the region, for one that may move or under no sun") {
    Digested d;
    const uint32_t tower   = d.world.add({d.shapes.cube, d.leaf, true});
    const uint32_t beside  = d.world.add({d.shapes.cube, d.solid, true});
    const uint32_t beneath = d.world.add({d.shapes.cube, d.solid, true});
    const uint32_t mover   = d.world.add({d.shapes.cube, d.solid});
    // Up and down the sun's ray through the region's middle.
    const glm::vec3 sun(0.3f, -1.0f, 0.2f);
    d.world.move(tower, {-12.0f, 40.0f, -8.0f});
    d.world.move(beneath, {12.0f, -40.0f, 8.0f});
    d.world.move(beside, {40.0f, 40.0f, 0.0f});
    d.world.move(mover, {-9.0f, 30.0f, -6.0f});
    d.fixed.follow(d.world.objects, d.mirror);

    const Math::AABB room{glm::vec3(-5.0f), glm::vec3(5.0f)};
    uint64_t shade = d.fixed.shadeDigest(room, sun);
    const auto moved = [&] {
        d.fixed.follow(d.world.objects, d.mirror);
        GLFixedWorld fresh;
        fresh.follow(d.world.objects, d.mirror);
        CHECK(d.fixed.shadeDigest(room, sun) == fresh.shadeDigest(room, sun));
        const uint64_t was = std::exchange(shade, d.fixed.shadeDigest(room, sun));
        return shade != was;
    };
    REQUIRE(shade != 0u);
    CHECK(d.fixed.digest(room, Reads::Cuts) == 0u);
    const uint64_t others = d.fixed.shadeDigest(room, {-1.0f, -1.0f, 0.0f});
    CHECK(others != 0u);
    CHECK(others != shade);
    CHECK(d.fixed.shadeDigest(room, {0.0f, -1.0f, 0.0f}) == 0u);
    CHECK(d.fixed.shadeDigest(room, glm::vec3(0.0f)) == 0u);

    d.edit(d.leaf, [](MaterialAsset& look) { look.albedo.r = 0.1f; });
    d.world.next();
    CHECK(!moved());
    d.world.move(beneath, {13.0f, -40.0f, 8.0f});
    d.world.move(beside, {41.0f, 40.0f, 0.0f});
    d.world.move(mover, {-9.0f, 31.0f, -6.0f});
    d.world.next({beside, beneath}, {mover});
    CHECK(!moved());

    d.world.move(tower, {-13.0f, 40.0f, -8.0f});
    d.world.next({tower});
    CHECK(moved());
    d.edit(d.leaf, [](MaterialAsset& look) { look.alphaCutoff = 0.25f; });
    d.world.next();
    CHECK(moved());
    d.world.move(tower, {-40.0f, 40.0f, -8.0f});
    d.world.next({tower});
    CHECK(moved());
    CHECK(shade == 0u);
    d.world.move(tower, {-12.0f, 40.0f, -8.0f});
    d.world.next({tower});
    CHECK(moved());
    d.world.set(tower, {d.shapes.cube, d.leaf, true, false});
    d.world.next({tower});
    CHECK(moved());
    CHECK(shade == 0u);
}

TEST("what shades a region is up once nothing it is drawn with is still coming, whatever comes in the region or beside it") {
    Digested d;
    const MeshHandle late   = d.resources.add(engineShape(EngineDefaults::Shapes::CUBE), "test:late");
    const uint32_t tower    = d.world.add({late, d.solid, true});
    const uint32_t standing = d.world.add({d.shapes.cube, d.solid, true});
    const glm::vec3 sun(0.3f, -1.0f, 0.2f);
    d.world.move(tower, {-12.0f, 40.0f, -8.0f});
    d.world.move(standing, glm::vec3(0.0f));
    const Math::AABB room{glm::vec3(-5.0f), glm::vec3(5.0f)};
    const Math::AABB apart{{35.0f, -5.0f, -5.0f}, {45.0f, 5.0f, 5.0f}};

    // Queued, and nothing of it up.
    d.mirror.sync(RenderView{}, d.resources);
    d.mirror.endFrame();
    REQUIRE(d.mirror.isComing(late));
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isUp(room));
    CHECK(!d.fixed.isShadeUp(room, sun));
    CHECK(d.fixed.isShadeUp(apart, sun));
    CHECK(d.fixed.isShadeUp(room, glm::vec3(0.0f)));

    raise(d.mirror, d.resources);
    d.world.next();
    d.fixed.follow(d.world.objects, d.mirror);
    CHECK(d.fixed.isShadeUp(room, sun));
}

TEST("a change of fixed objects is taken as it is named: no frame that follows on goes over every object, whether it changes one, many or a mesh's copy, and one more pass is made for a region not asked about in the frame before, and for a frame missed, which keeps the regions") {
    Digested d;
    constexpr uint32_t OBJECTS = 300;
    const Listed crate{d.shapes.cube, d.solid, true};
    for (uint32_t o = 0; o < OBJECTS; ++o) d.world.add(crate);
    const glm::vec3 sun(0.3f, -1.0f, 0.2f);
    const Math::AABB here{glm::vec3(-5.0f), glm::vec3(5.0f)};
    const Math::AABB there{{1.0f, -5.0f, -5.0f}, {11.0f, 5.0f, 5.0f}};
    // The passes @p frame takes; its digests must match a fresh world's.
    const auto passesOf = [&](const auto& frame) {
        frame();
        const uint64_t before = d.fixed.passes();
        d.fixed.follow(d.world.objects, d.mirror);
        GLFixedWorld fresh;
        fresh.follow(d.world.objects, d.mirror);
        for (const Reads reads : {Reads::Looks, Reads::Cuts}) {
            CHECK(d.fixed.digest(reads) == fresh.digest(reads));
            CHECK(d.fixed.digest(here, reads) == fresh.digest(here, reads));
        }
        CHECK(d.fixed.shadeDigest(here, sun) == fresh.shadeDigest(here, sun));
        return d.fixed.passes() - before;
    };
    CHECK(passesOf([] {}) == 3u);

    CHECK(passesOf([&] { d.world.next(); }) == 0u);
    CHECK(passesOf([&] {
        d.world.move(5, {0.0f, 1.0f, 0.0f});
        d.world.next({5});
    }) == 0u);
    CHECK(passesOf([&] {
        std::vector<uint32_t> cut;
        for (uint32_t o = 0; o < OBJECTS; o += 3) {
            d.world.set(o, {d.shapes.sphere, d.leaf, true, o % 2 == 0});
            cut.push_back(o);
        }
        d.world.next(cut);
    }) == 0u);
    CHECK(passesOf([&] {
        d.world.removeLast();
        d.world.next();
    }) == 0u);
    CHECK(passesOf([&] {
        d.resources.edit(d.shapes.cube).vertices[0].position *= 3.0f;
        d.resources.edit(d.shapes.cube).computeAndSetBounds();
        d.resources.commit(d.shapes.cube);
        raise(d.mirror, d.resources);
        d.world.next();
    }) == 0u);

    const auto askThere = [&] {
        const uint64_t known = d.fixed.passes();
        d.fixed.digest(there, Reads::Looks);
        d.fixed.digest(there, Reads::Cuts);
        return d.fixed.passes() - known;
    };
    CHECK(askThere() == 1u);
    CHECK(passesOf([&] { d.world.next(); }) == 0u);
    CHECK(askThere() == 0u);
    // A frame it was not asked about in.
    CHECK(passesOf([&] { d.world.next(); }) == 0u);
    CHECK(passesOf([&] { d.world.next(); }) == 0u);
    CHECK(askThere() == 1u);

    // Changed in a frame that is missed.
    CHECK(passesOf([&] {
        d.world.move(5, {0.0f, 2.0f, 0.0f});
        d.world.next({5});
        d.world.next();
    }) == 1u);
}

TEST("a world that replaces another is digested as its own, though its cull counts its changes from the same start") {
    Digested d;
    d.world.add({d.shapes.cube, d.solid, true});
    d.fixed.follow(d.world.objects, d.mirror);
    const uint64_t before = d.fixed.digest(Reads::Looks);

    const ListedWorld other(2, {d.shapes.sphere, d.solid, true});
    REQUIRE(other.objects.fixedSerial == d.world.objects.fixedSerial);
    GLFixedWorld fresh;
    fresh.follow(other.objects, d.mirror);
    d.fixed.follow(other.objects, d.mirror);
    CHECK(d.fixed.digest(Reads::Looks) == fresh.digest(Reads::Looks));
    CHECK(d.fixed.digest(Reads::Looks) != before);
}
