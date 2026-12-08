// Meshes and textures that are cooked and read on the thread pool.

#include <filesystem>
#include <optional>
#include <utility>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/cooked/asset_cook.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/async_load_queue.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/game.h"
#include "harness/scratch.h"
#include "harness/workers.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

void waitForDecodes(const ResourceManager& resources, size_t meshes, size_t textures) {
    AsyncLoadQueue& queue = *resources.loads();
    std::vector<MeshLoadCompletion>    doneMeshes;
    std::vector<TextureLoadCompletion> doneTextures;
    const auto decoded = [&] {
        for (MeshLoadCompletion& done : queue.drainMeshes()) doneMeshes.push_back(std::move(done));
        for (TextureLoadCompletion& done : queue.drainTextures()) doneTextures.push_back(std::move(done));
        return doneMeshes.size() >= meshes && doneTextures.size() >= textures;
    };
    WAIT_FOR(decoded());
    const size_t gotMeshes = doneMeshes.size(), gotTextures = doneTextures.size();
    for (MeshLoadCompletion& done : doneMeshes) queue.pushMesh(std::move(done));
    for (TextureLoadCompletion& done : doneTextures) queue.pushTexture(std::move(done));
    REQUIRE(gotMeshes == meshes);
    REQUIRE(gotTextures == textures);
}

std::vector<uint8_t> texels() {
    std::vector<uint8_t> out(8 * 8 * 4);
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<uint8_t>(i * 5);
    return out;
}

} // namespace

TEST("a mesh and a texture loaded in the background stay empty until a frame lands them") {
    const auto root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeImage(root / "assets/wall.png", 8, 8, 4, texels());

    Game game;
    ResourceManager& resources = game.resources();
    const MeshHandle mesh = loadAsset<MeshAsset>("assets/box.obj:mesh0", resources);
    const TextureHandle texture = loadTexture("assets/wall.png", {}, resources);
    REQUIRE(mesh);
    REQUIRE(texture);
    CHECK(loadAsset<MeshAsset>("assets/box.obj:mesh0", resources) == mesh);
    CHECK(loadTexture("assets/wall.png", {}, resources) == texture);
    const uint64_t meshVersion    = resources.get(mesh).version();
    const uint64_t textureVersion = resources.get(texture).version();

    // The pool has read both, but only the main thread lands them.
    waitForDecodes(resources, 1, 1);
    CHECK(resources.get(mesh).loading);
    CHECK(resources.get(mesh).vertices.empty());
    CHECK(resources.get(texture).loading);
    CHECK(resources.get(texture).pixelData.empty());

    game.run(1);
    const MeshAsset&    box  = resources.get(mesh);
    const TextureAsset& wall = resources.get(texture);
    CHECK(!box.loading);
    CHECK(box.indices.size() == 36);
    CHECK(box.version() > meshVersion);
    CHECK(box.name() == "assets/box.obj:mesh0");
    CHECK(!wall.loading);
    CHECK(wall.params.width == 8);
    // What the cook baked, with its mip chain, and not the file's own pixels.
    const std::optional<TableRow> row = AssetFolder::project().find("assets/wall.png", "Color");
    REQUIRE(row);
    TextureAsset baked;
    REQUIRE(AssetCook::readTexture(AssetFolder::project().cookedFile(row->cooked), baked));
    CHECK(wall.pixelData == baked.pixelData);
    CHECK(wall.params.mipLevels == 4);
    CHECK(wall.isSrgb());
    CHECK(wall.version() > textureVersion);
}

TEST("two engines in one process each land their own loads") {
    const auto root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeImage(root / "assets/wall.png", 8, 8, 4, texels());

    Game first;
    Game second;
    HeldWorkers held;
    std::vector<std::pair<MeshHandle, TextureHandle>> loads;
    for (Game* game : {&first, &second}) {
        loads.emplace_back(
            loadAsset<MeshAsset>("assets/box.obj:mesh0", game->resources()),
            loadTexture("assets/wall.png", {}, game->resources())
        );
    }
    while (Vkm::Platform::runQueued()) {}
    held.release();

    first.run(1);
    second.run(1);
    for (size_t i = 0; i < loads.size(); ++i) {
        const ResourceManager& resources = (i == 0 ? first : second).resources();
        CHECK(!resources.get(loads[i].first).loading);
        CHECK(resources.get(loads[i].first).indices.size() == 36);
        CHECK(!resources.get(loads[i].second).loading);
        CHECK(resources.get(loads[i].second).params.width == 8);
    }
}

TEST("a read under way lands in the manager its asset was swapped into") {
    const auto root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));

    ResourceManager asked;
    ResourceManager took;
    HeldWorkers held;
    const MeshHandle mesh = loadAsset<MeshAsset>("assets/box.obj:mesh0", asked);
    REQUIRE(mesh);
    asked.swap(took);
    while (Vkm::Platform::runQueued()) {}
    held.release();

    REQUIRE(asked.loads()->drainMeshes().empty());
    REQUIRE(awaitAsyncLoads(took));
    CHECK(!took.get(mesh).loading);
    CHECK(took.get(mesh).indices.size() == 36);
    CHECK(awaitAsyncLoads(asked));
}

TEST("a decode for an asset replaced or removed while it ran is dropped, and the others land") {
    const auto root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeImage(root / "assets/a.png", 8, 8, 4, texels());
    writeImage(root / "assets/b.png", 8, 8, 4, texels());

    Game game;
    ResourceManager& resources = game.resources();
    const MeshHandle mesh = loadAsset<MeshAsset>("assets/box.obj:mesh0", resources);
    const TextureHandle dropped = loadTexture("assets/a.png", {}, resources);
    const TextureHandle kept    = loadTexture("assets/b.png", {}, resources);

    // The name goes to a new asset, as on a scene load or a script reload.
    MeshAsset other;
    other.vertices.resize(3);
    other.indices = {0, 1, 2};
    REQUIRE(resources.add(std::move(other), "assets/box.obj:mesh0") == mesh);
    resources.remove(dropped);

    waitForDecodes(resources, 1, 2);
    game.run(1);
    CHECK(resources.get(mesh).indices.size() == 3);
    CHECK(!resources.get(mesh).loading);
    CHECK(!resources.isAlive(dropped));
    CHECK(resources.countOfType<TextureAsset>() == 1);
    CHECK(!resources.get(kept).loading);
    CHECK(resources.get(kept).params.width == 8);
    CHECK(!resources.get(kept).pixelData.empty());
}

TEST("a decode that fails leaves its asset empty, no longer loading and as its read left it, and says so") {
    const auto root = openCookingProject();
    writeText(root / "assets/bad.png", "not an image");
    const std::string glb = boxGlb({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    writeText(root / "assets/cut.glb", glb.substr(0, glb.size() / 2));

    Game game;
    ResourceManager& resources = game.resources();
    const TextureHandle texture = loadTexture("assets/bad.png", {TextureUsage::Data, {}}, resources);
    const MeshHandle mesh = loadAsset<MeshAsset>("assets/cut.glb:mesh0", resources);
    REQUIRE(texture);
    REQUIRE(mesh);
    // There is nothing to decode, so the load is refused at once.
    CHECK(!loadAsset<MeshAsset>("assets/missing.obj:mesh0", resources));
    CHECK(countInLog("its file assets/missing.obj is not there") == 1);
    waitForDecodes(resources, 1, 1);
    game.run(1);
    CHECK(!resources.get(texture).loading);
    CHECK(resources.get(texture).pixelData.empty());
    CHECK(!resources.get(mesh).loading);
    CHECK(resources.get(mesh).vertices.empty());
    // A failed first read counts as a read, so a world's load keeps the empty asset.
    CHECK(resources.get(texture).isAsRead());
    CHECK(resources.get(mesh).isAsRead());
    CHECK(countInLog("assets/bad.png: its file could not be read - it is left empty") == 1);
    CHECK(countInLog("assets/cut.glb:mesh0: its file could not be read - it is left empty") == 1);
}

TEST("a read again that fails leaves what code made of an asset as it is and not as read, on the pool as on the frame's thread") {
    const auto root = openCookingProject();
    writeImage(root / "assets/wall.png", 8, 8, 4, texels());
    writeText(root / "assets/moss.material", R"({"roughness": 0.75})");

    Game game;
    ResourceManager& resources = game.resources();
    const TextureHandle wall   = loadTexture("assets/wall.png", {}, resources);
    const MaterialHandle moss  = loadAsset<MaterialAsset>("assets/moss.material", resources);
    REQUIRE(wall);
    REQUIRE(moss);
    REQUIRE(awaitAsyncLoads(resources));

    // Changed in code, so a world's load would read both again. Then their cooked files are broken.
    const std::vector<uint8_t> made(resources.get(wall).pixelData.size(), 7);
    resources.edit(wall).pixelData = made;
    resources.commit(wall);
    resources.edit(moss).roughness = 0.1f;
    resources.commit(moss);
    const uint64_t version = resources.get(wall).version();
    const std::optional<TableRow> wallRow = AssetFolder::project().find("assets/wall.png", "Color");
    const std::optional<TableRow> mossRow = AssetFolder::project().find("assets/moss.material", "");
    REQUIRE(wallRow);
    REQUIRE(mossRow);
    std::filesystem::remove(AssetFolder::project().cookedFile(wallRow->cooked));
    writeText(AssetFolder::project().cookedFile(mossRow->cooked), "");
    openAsRuntime();

    CHECK(reloadAsset(AssetType::Texture, "assets/wall.png", {}, resources));
    CHECK(!reloadAsset(AssetType::Material, "assets/moss.material", {}, resources));
    waitForDecodes(resources, 0, 1);
    game.run(1);
    // It still counts as made by code, so a host that frees what came from a read keeps these pixels.
    CHECK(resources.get(wall).pixelData == made);
    CHECK(resources.get(wall).version() == version);
    CHECK(!resources.get(wall).isAsRead());
    CHECK(resources.get(moss).roughness == 0.1f);
    CHECK(!resources.get(moss).isAsRead());
    CHECK(countInLog("assets/wall.png: its file could not be read again - it is left as it was") == 1);
}
