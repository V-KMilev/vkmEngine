// Which assets belong to a world, and which changed since they were read.

#include <cstddef>
#include <string>

#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_set.h"
#include "resource/resource_manager.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

MeshAsset meshOf(size_t vertices) {
    MeshAsset mesh;
    mesh.vertices.resize(vertices);
    return mesh;
}

} // namespace

TEST("an asset is as read until a commit, a swap or a replace after its read, and one made in code never is") {
    ResourceManager resources;
    const MaterialHandle made = resources.add(MaterialAsset{}, "game:made");
    CHECK(!resources.get(made).isAsRead());

    const MaterialHandle read = resources.add(MaterialAsset{}, "assets/read.material");
    resources.markRead(read);
    CHECK(resources.get(read).isAsRead());
    resources.commit(read);
    CHECK(!resources.get(read).isAsRead());

    resources.markRead(read);
    CHECK(resources.get(read).isAsRead());
    MaterialAsset other;
    other.roughness = 0.25f;
    REQUIRE(resources.swapValue(read, other));
    CHECK(!resources.get(read).isAsRead());
    resources.markRead(read);
    resources.add(MaterialAsset{}, "assets/read.material");
    CHECK(!resources.get(read).isAsRead());
}

TEST("dropping a world's assets takes out those named, hands their values back, and leaves hidden ones and fonts") {
    ResourceManager resources;
    const MeshHandle kept = resources.add(meshOf(1), "assets/kept.glb:mesh0");
    const MeshHandle gone = resources.add(meshOf(2), "assets/gone.glb:mesh0");
    const MaterialHandle made = resources.add(MaterialAsset{}, "game:made");
    const MeshHandle hidden = resources.addPrivate(meshOf(3), "system:chunk");
    const FontHandle project = resources.add(FontAsset{}, "assets/fonts/Title.ttf");
    const uint64_t epoch  = resources.epoch();
    const uint64_t before = resources.revision<MeshAsset>();

    const AssetSet world = resources.worldAssets();
    CHECK(world.has(kept));
    CHECK(world.has(made));
    CHECK(!world.has(hidden));
    CHECK(!world.has(project));
    CHECK(world.size() == 3u);

    AssetSet reached;
    reached.add(kept);
    size_t asked = 0;
    const TakenAssets taken = resources.dropWorldAssets([&](AssetType type, StorageIndex key) {
        ++asked;
        return !reached.has(type, key);
    });
    CHECK(asked == 3u);
    CHECK(taken.size() == 2u);
    CHECK(resources.isAlive(kept));
    CHECK(!resources.isAlive(gone));
    CHECK(!resources.isAlive(made));
    CHECK(!resources.findByName<MeshAsset>("assets/gone.glb:mesh0"));
    CHECK(resources.isAlive(hidden));
    CHECK(resources.isAlive(project));
    // The values handed back are the dropped ones: each that stays keeps its own.
    CHECK(resources.get(kept).vertices.size() == 1u);
    CHECK(resources.get(hidden).vertices.size() == 3u);
    CHECK(resources.epoch() == epoch);
    CHECK(resources.revision<MeshAsset>() != before);

    const MeshHandle again = resources.add(MeshAsset{}, "assets/gone.glb:mesh0");
    CHECK(again != gone);
    CHECK(resources.findByName<MeshAsset>("assets/gone.glb:mesh0") == again);
}
