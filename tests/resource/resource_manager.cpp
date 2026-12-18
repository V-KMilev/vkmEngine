// Assets are added, found and changed by name and by handle.

#include <string>

#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;

namespace {

MeshAsset triangle(float x) {
    MeshAsset mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position.x = x;
    mesh.indices                = {0, 1, 2};
    return mesh;
}

// A const manager never makes a place for a kind.
size_t everyKind(const ResourceManager& resources) {
    size_t count = 0;
#define VKM_TEST_COUNT_KIND(tag, Asset, name, dir, cooked) count += resources.countOfType<Asset>();
    VKM_ASSET_KINDS(VKM_TEST_COUNT_KIND)
#undef VKM_TEST_COUNT_KIND
    return count;
}

} // namespace

TEST("an asset is found by name and by handle, and a removed one's handle goes stale") {
    ResourceManager resources;
    const MeshHandle wall = resources.add(triangle(1.0f), "wall");
    REQUIRE(wall);
    CHECK(resources.findByName<MeshAsset>("wall") == wall);
    CHECK(resources.nameOf(AssetType::Mesh, wall.key) == "wall");
    CHECK(resources.get(wall).name() == "wall");
    CHECK(resources.get(wall).vertices[0].position.x == 1.0f);
    CHECK(!resources.findByName<MeshAsset>("floor"));
    CHECK(resources.nameOf(AssetType::Mesh, StorageIndex{}).empty());
    CHECK(!resources.findByName<TextureAsset>("wall"));

    resources.remove(wall);
    CHECK(!resources.isAlive(wall));
    CHECK(resources.tryGet(wall) == nullptr);
    CHECK(!resources.findByName<MeshAsset>("wall"));

    // It may take the freed slot, and the old handle must not reach it.
    const MeshHandle next = resources.add(triangle(2.0f), "next");
    CHECK(resources.isAlive(next));
    CHECK(!resources.isAlive(wall));
    CHECK(resources.tryEdit(wall) == nullptr);
    CHECK(resources.countOfType<MeshAsset>() == 1);
}

TEST("adding under a taken name replaces the asset in place, its handle kept and its version moved on") {
    ResourceManager resources;
    const MeshHandle first = resources.add(triangle(1.0f), "crate");
    const uint64_t   uid   = resources.get(first).uid();
    const uint64_t   seen  = resources.get(first).version();

    // As a behavior's onStart does after a script reload.
    const MeshHandle again = resources.add(triangle(2.0f), "crate");
    CHECK(again == first);
    CHECK(resources.countOfType<MeshAsset>() == 1);
    CHECK(resources.get(first).vertices[0].position.x == 2.0f);
    CHECK(resources.get(first).name() == "crate");
    // Past every version that the backend has seen. The new uid outdates a decode of the old asset.
    CHECK(resources.get(first).version() > seen);
    CHECK(resources.get(first).uid() != uid);
}

TEST("a committed or swapped asset moves its version, under the same name, handle and uid") {
    ResourceManager resources;
    const MeshHandle mesh    = resources.add(triangle(1.0f), "mesh");
    const uint64_t   version = resources.get(mesh).version();

    resources.edit(mesh).vertices[0].position.x = 5.0f;
    CHECK(resources.get(mesh).version() == version);
    resources.commit(mesh);
    CHECK(resources.get(mesh).version() == version + 1);

    const uint64_t uid = resources.get(mesh).uid();
    MeshAsset rebuilt  = triangle(9.0f);
    resources.swapValue(mesh, rebuilt);
    CHECK(resources.get(mesh).vertices[0].position.x == 9.0f);
    CHECK(resources.get(mesh).name() == "mesh");
    CHECK(resources.get(mesh).uid() == uid);
    CHECK(resources.get(mesh).version() == version + 2);
    CHECK(rebuilt.vertices[0].position.x == 5.0f);
    CHECK(resources.findByName<MeshAsset>("mesh") == mesh);
}

TEST("what a cache over the assets keys on is moved by an add, a commit, a swap, a replacement, a rename, a removal and another graph, for every asset and its own kind and never another's, and without the adds by what changed an asset held alone") {
    ResourceManager resources;
    const MeshHandle mesh = resources.add(triangle(1.0f), "mesh");
    resources.add(TextureAsset{}, "texture");

    // Which of the revision numbers @p act moved.
    struct Moved {
        bool all;
        bool meshes;
        bool withOthers;  // Of the meshes and the materials together.
        bool others;      // Of the materials and the textures.
        bool held;        // Of the meshes, not counting adds.
    };
    const auto movedBy = [&](const auto& act) {
        const uint64_t all    = resources.revision();
        const uint64_t meshes = resources.revision<MeshAsset>();
        const uint64_t with   = resources.revision<MaterialAsset, MeshAsset>();
        const uint64_t others = resources.revision<MaterialAsset, TextureAsset>();
        const uint64_t held   = resources.revisionWithoutAdds<MeshAsset>();
        act();
        return Moved{
            resources.revision() != all,
            resources.revision<MeshAsset>() != meshes,
            resources.revision<MaterialAsset, MeshAsset>() != with,
            resources.revision<MaterialAsset, TextureAsset>() != others,
            resources.revisionWithoutAdds<MeshAsset>() != held
        };
    };
    const auto every = [](const Moved& moved) {
        return moved.all && moved.meshes && moved.withOthers && moved.others && moved.held;
    };
    const auto ofMeshes = [](const Moved& moved, bool held) {
        return moved.all && moved.meshes && moved.withOthers && !moved.others && moved.held == held;
    };

    MeshHandle added;
    MeshAsset  other = triangle(3.0f);
    CHECK(ofMeshes(movedBy([&] { added = resources.add(triangle(2.0f), "added"); }), false));
    CHECK(ofMeshes(movedBy([&] { resources.rename(added, "renamed"); }), true));
    CHECK(ofMeshes(movedBy([&] { resources.commit(mesh); }), true));
    CHECK(ofMeshes(movedBy([&] { resources.commit(mesh, GridRegion{0, 0, 0, 0}); }), true));
    CHECK(ofMeshes(movedBy([&] { resources.swapValue(mesh, other); }), true));
    CHECK(ofMeshes(movedBy([&] { resources.add(triangle(4.0f), "mesh"); }), true));
    CHECK(ofMeshes(movedBy([&] { resources.remove(added); }), true));

    const Moved still = movedBy([&] {
        resources.edit(mesh).vertices[0].position.x = 7.0f;
        resources.markRead(mesh);
        resources.findByName<MeshAsset>("mesh");
    });
    CHECK(!(still.all || still.meshes || still.withOthers || still.others || still.held));

    // To a number that this graph never had, so a cache that compares only the number never mistakes the graphs.
    ResourceManager next;
    next.add(triangle(5.0f), "mesh");
    const uint64_t last = resources.revision<MeshAsset>();
    CHECK(every(movedBy([&] { resources.swap(next); })));
    CHECK(resources.revision<MeshAsset>() > last);
    CHECK(every(movedBy([&] { resources.swap(next); })));
}

TEST("an unnamed asset is called asset, then asset (2), and a rename onto a taken name is suffixed, never replacing") {
    ResourceManager resources;
    const MeshHandle a = resources.add(triangle(1.0f));
    const MeshHandle b = resources.add(triangle(2.0f));
    CHECK(resources.get(a).name() == "asset");
    CHECK(resources.get(b).name() == "asset (2)");
    CHECK(a != b);

    const MeshHandle door = resources.add(triangle(3.0f), "door");
    // A slip in a name field must not destroy the other asset.
    resources.rename(b, "door");
    CHECK(resources.get(b).name() == "door (2)");
    CHECK(resources.findByName<MeshAsset>("door") == door);
    CHECK(resources.get(door).vertices[0].position.x == 3.0f);
    CHECK(resources.findByName<MeshAsset>("door (2)") == b);
    CHECK(!resources.findByName<MeshAsset>("asset (2)"));

    resources.rename(a, "");
    CHECK(resources.get(a).name() == "asset");
    CHECK(resources.countOfType<MeshAsset>() == 3);
}

TEST("findOrAdd makes an asset once and keeps what stands under its name") {
    ResourceManager resources;
    int made = 0;
    const auto make = [&] {
        ++made;
        return triangle(static_cast<float>(made));
    };
    const MeshHandle first  = resources.findOrAdd<MeshAsset>("game:red", make);
    const MeshHandle second = resources.findOrAdd<MeshAsset>("game:red", make);
    CHECK(first == second);
    CHECK(made == 1);
    CHECK(resources.get(first).vertices[0].position.x == 1.0f);
    CHECK(resources.get(first).name() == "game:red");
}

TEST("a new manager has a place for every asset kind, and keeps it through a clear and a swap") {
    // A kind without a place would fail here, because a const manager never makes one.
    const ResourceManager fresh;
    CHECK(everyKind(fresh) == 0);
    CHECK(!fresh.findByName<AudioClipAsset>("chime"));

    ResourceManager live;
    ResourceManager staging;
    live.add(triangle(1.0f), "old");
    const Handle<FontAsset> font = live.add(FontAsset{}, "ui:font");
    staging.add(triangle(2.0f), "new");
    staging.add(SkeletonAsset{}, "rig");

    // A scene load swaps its staging graph in, and the fonts stay in the live graph.
    const uint64_t epoch = live.epoch();
    live.swap(staging);
    CHECK(live.epoch() != epoch);
    CHECK(live.findByName<MeshAsset>("new"));
    CHECK(live.findByName<SkeletonAsset>("rig"));
    CHECK(!live.findByName<MeshAsset>("old"));
    CHECK(staging.findByName<MeshAsset>("old"));
    CHECK(live.findByName<FontAsset>("ui:font") == font);
    CHECK(staging.countOfType<FontAsset>() == 0);

    live.clear();
    CHECK(everyKind(live) == 1);
    CHECK(live.findByName<FontAsset>("ui:font") == font);
    const ResourceManager& cleared = live;
    CHECK(everyKind(cleared) == 1);
    CHECK(everyKind(staging) == 1);
}

TEST("a skeleton or a clip posing would read past its arrays is refused as it enters, said why, the graph left as it was") {
    ResourceManager resources;
    SkeletonAsset rig;
    rig.bones       = {{"hips", -1}, {"spine", 0}};
    rig.inverseBind = {glm::mat4(1.0f), glm::mat4(1.0f)};
    rig.bindPose    = {BonePose{}, BonePose{}};
    const SkeletonHandle sound = resources.add(SkeletonAsset(rig), "rig");
    REQUIRE(sound);

    // A parent after its child, so that posing would read a transform that is not written yet.
    SkeletonAsset backwards = rig;
    backwards.bones[0].parent = 1;
    CHECK(!resources.add(SkeletonAsset(backwards), "backwards"));
    CHECK(!resources.findByName<SkeletonAsset>("backwards"));
    CHECK(!resources.add(SkeletonAsset(backwards), "rig"));
    resources.swapValue(sound, backwards);
    CHECK(resources.get(sound).bones[0].parent == -1);
    CHECK(Vkm::Test::countInLog("cannot be posed - bone 0 names parent 1, which is not a bone before it") == 3);

    AnimationClipAsset clip;
    clip.skeleton = "rig";
    clip.duration = 1.0f;
    clip.bones.resize(2);
    clip.bones[1].rotation = {0, 2};
    clip.rotationTimes     = {0.0f};
    clip.rotations         = {glm::quat(1.0f, 0.0f, 0.0f, 0.0f)};
    CHECK(!resources.add(AnimationClipAsset(clip), "walk"));
    CHECK(Vkm::Test::countInLog("Clip 'walk' cannot be played - bone 1 names keys past the 0/1/0 it has") == 1);
    CHECK(resources.countOfType<AnimationClipAsset>() == 0);
    CHECK(resources.countOfType<SkeletonAsset>() == 1);
}
