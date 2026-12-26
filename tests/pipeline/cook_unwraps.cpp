// The lightmap coordinates of a mesh: which meshes get them, what their cook holds up, and who loads them.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <new>
#include <optional>
#include <string>
#include <vector>

#include "cook/cook.h"
#include "cook/game_cook.h"
#include "cook/package_list.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "mesh/lightmap_unwrap.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

namespace {

const std::string BOX = "assets/box.obj:mesh0";

std::string boxText(float height) {
    return objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, height, 1.0f}));
}

fs::path openWithBox() {
    const fs::path root = openCookingProject();
    writeText(root / "assets/box.obj", boxText(1.0f));
    REQUIRE(Cook::cookFile(AssetFolder::project(), "assets/box.obj"));
    return root;
}

bool hasRow(const std::string& name, const char* use) {
    return AssetFolder::project().find(name, use).has_value();
}

MeshAsset loaded(const std::string& name) {
    ResourceManager resources;
    const MeshHandle mesh = loadAsset<MeshAsset>(name, resources);
    REQUIRE(mesh);
    REQUIRE(awaitAsyncLoads(resources));
    return resources.get(mesh);
}

// It is smooth, so its charts are few and large.
MeshAsset rolling(uint32_t across) {
    MeshAsset mesh;
    for (uint32_t z = 0; z <= across; ++z) {
        for (uint32_t x = 0; x <= across; ++x) {
            Vertex v{};
            v.position = {0.1f * x, 0.2f * std::sin(0.02f * x) * std::cos(0.02f * z), 0.1f * z};
            v.normal   = {0.0f, 1.0f, 0.0f};
            v.tangent  = {1.0f, 0.0f, 0.0f, 1.0f};
            mesh.vertices.push_back(v);
        }
    }
    for (uint32_t z = 0; z < across; ++z) {
        for (uint32_t x = 0; x < across; ++x) {
            const uint32_t at    = z * (across + 1) + x;
            const uint32_t above = at + across + 1;
            mesh.indices.insert(mesh.indices.end(), {at, above, at + 1, at + 1, above, above + 1});
        }
    }
    return mesh;
}

} // namespace

TEST("a world wants the charts of each mesh that baked light falls on: fixed, opaque and unskinned, or a terrain's plant") {
    const fs::path root = openWithBox();
    writeText(root / "assets/ball.obj", boxText(2.0f));
    writeText(root / "assets/fern.obj", boxText(3.0f));
    writeText(root / "assets/rig.gltf", riggedGltf());

    World world;
    const auto mesh = [&](const std::string& name) {
        const MeshHandle handle = loadAsset<MeshAsset>(name, world.resources);
        REQUIRE(handle);
        return handle;
    };
    MaterialAsset clear;
    clear.type = MaterialType::Transparent;
    const MaterialHandle paint = world.resources.add(MaterialAsset{}, "paint");
    const MaterialHandle glass = world.resources.add(std::move(clear), "glass");
    const auto stand = [&](MeshHandle drawn, MaterialHandle material, bool movable) {
        const EntityId id = world.scene.createEntity();
        Mesh draw;
        draw.mesh     = drawn;
        draw.material = material;
        draw.movable  = movable;
        world.scene.add(id, draw);
        return id;
    };
    const MeshHandle box  = mesh(BOX);
    const MeshHandle ball = mesh("assets/ball.obj:mesh0");
    const MeshHandle fern = mesh("assets/fern.obj:mesh0");
    const MeshHandle made = world.resources.add(engineShape(EngineShapes::CUBE), "made in code");
    REQUIRE(awaitAsyncLoads(world.resources));

    using Names = std::vector<std::string>;
    const auto wanted = [&] { return meshesToUnwrap(world.scene, world.resources); };
    const EntityId moving = stand(box, paint, true);
    stand(ball, glass, false);
    stand(mesh("assets/rig.gltf:mesh0"), paint, false);
    stand(made, paint, false);
    REQUIRE(awaitAsyncLoads(world.resources));
    CHECK(wanted() == Names{});

    world.scene.get<Mesh>(moving).movable = false;
    stand(box, paint, false);
    CHECK(wanted() == Names{BOX});

    TerrainAsset ground;
    TerrainFoliage ferns;
    TerrainPlantPart part;
    part.mesh     = fern;
    part.material = paint;
    ferns.parts   = {part};
    ground.foliage.push_back(ferns);
    Terrain terrain;
    terrain.terrain = world.resources.add(std::move(ground), "ground");
    world.scene.add(world.scene.createEntity(), terrain);
    CHECK(wanted() == (Names{BOX, "assets/fern.obj:mesh0"}));
}

TEST("a load takes a mesh with its charts from when they are cooked until its file is saved again, and else the mesh alone") {
    const fs::path root = openWithBox();
    const fs::path box  = root / "assets/box.obj";
    AssetFolder& folder = AssetFolder::project();
    CHECK(loaded(BOX).lightmapUVs.empty());

    REQUIRE(unwrapped(BOX));
    folder.saveChanges();
    const MeshAsset charted = loaded(BOX);
    CHECK(charted.lightmapUVs.size() == charted.vertices.size());
    CHECK(charted.chartsOf == BOX);
    CHECK(charted.lightmapSide > 0u);
    openAsRuntime();
    CHECK(!loaded(BOX).lightmapUVs.empty());

    setCooker(&Cook::cookAsset);
    saveAgain(box, [&] { writeText(box, boxText(3.0f)); });
    const MeshAsset taller = loaded(BOX);
    CHECK(taller.lightmapUVs.empty());
    CHECK(taller.bounds.max.y == 3.0f);
    CHECK(!hasRow(BOX, LIGHTMAP_USE));
    openAsRuntime();
    CHECK(loaded(BOX).bounds.max.y == 3.0f);

    setCooker(&Cook::cookAsset);
    REQUIRE(unwrapped(BOX));
    CHECK(loaded(BOX).bounds.max.y == 3.0f);
    CHECK(!loaded(BOX).lightmapUVs.empty());

    // Three corners on one line have no surface, which is found and said once.
    saveAgain(box, [&] { writeText(box, "v 0 0 0\nv 1 0 0\nv 2 0 0\nvn 0 1 0\nvt 0 0\nf 1/1/1 2/1/1 3/1/1\n"); });
    REQUIRE(Cook::cookFile(folder, "assets/box.obj"));
    for (int ask = 0; ask < 2; ++ask) CHECK(!unwrapped(BOX));
    CHECK(countInLog("has no surface to unwrap") == 1);
    CHECK(folder.failsStill(BOX, LIGHTMAP_USE));
    CHECK(loaded(BOX).indices.size() == 3u);
}

TEST("an unwrap holds up no cook and no load of its mesh, leaves no trace when it is stopped or its mesh changes, and is not lost to an export that leaves the mesh as it was") {
    const fs::path root = openWithBox();
    const fs::path box  = root / "assets/box.obj";
    AssetFolder& folder = AssetFolder::project();
    const auto endsAtOnce = [&](const char* how, const auto& progress) {
        std::printf("  %s\n", how);
        int asks = 0;
        CHECK(!Cook::cookUnwrapped(folder, BOX, [&] { return ++asks > 1 || progress(); }));
        CHECK(asks == 1);
        CHECK(!hasRow(BOX, LIGHTMAP_USE));
        CHECK(!folder.failsStill(BOX, LIGHTMAP_USE));
    };
    endsAtOnce("stopped", [&] {
        CHECK(Cook::cookFile(folder, "assets/box.obj"));
        CHECK(loaded(BOX).indices.size() == 36u);
        return false;
    });
    const auto exportAgain = [&](const std::string& text) {
        saveAgain(box, [&] { writeText(box, text); });
        return Cook::cookFile(folder, "assets/box.obj");
    };
    endsAtOnce("its mesh changed", [&] { return exportAgain(boxText(2.0f)); });
    CHECK(loaded(BOX).bounds.max.y == 2.0f);

    // One that broke off is tried again with the next export, and not before.
    CHECK(!Cook::cookUnwrapped(folder, BOX, []() -> bool { throw std::bad_alloc(); }));
    CHECK(folder.failsStill(BOX, LIGHTMAP_USE));
    REQUIRE(exportAgain("# Again.\n" + boxText(2.0f)));
    CHECK(!folder.failsStill(BOX, LIGHTMAP_USE));

    // The table is written once for all the meshes that a world asks for, and not after each.
    const std::string table = readText(folder.tableFile());
    int asks = 0;
    REQUIRE(Cook::cookUnwrapped(folder, BOX, [&] { return ++asks > 1 || exportAgain("# The same mesh.\n" + boxText(2.0f)); }));
    CHECK(readText(folder.tableFile()) == table);
    folder.saveChanges();
    CHECK(readText(folder.tableFile()) != table);
    CHECK(hasRow(BOX, LIGHTMAP_USE));
    // It is cooked already, so nothing is unwrapped.
    int again = 0;
    CHECK(Cook::cookUnwrapped(folder, BOX, [&] { return ++again > 0; }));
    CHECK(again == 0);

    // An export saved while it runs, and cooked after it, finds the charts too.
    REQUIRE(exportAgain(boxText(3.0f)));
    CHECK(!Cook::cookUnwrapped(folder, BOX, [&] {
        saveAgain(box, [&] { writeText(box, "# The same mesh.\n" + boxText(3.0f)); });
        return true;
    }));
    CHECK(!hasRow(BOX, LIGHTMAP_USE));
    REQUIRE(Cook::cookFile(folder, "assets/box.obj"));
    CHECK(Cook::cookUnwrapped(folder, BOX, [&] { return ++again > 0; }));
    CHECK(again == 0);
}

TEST("a mesh of a quarter of a million triangles gets its charts, on the side they were packed for") {
    MeshAsset ground = rolling(354);
    REQUIRE(ground.indices.size() > 3u * 250000u);
    REQUIRE(unwrapLightmap(ground, "ground"));
    CHECK(ground.lightmapUVs.size() == ground.vertices.size());
    for (const glm::vec2& uv : ground.lightmapUVs) {
        REQUIRE(uv.x >= 0.0f);
        REQUIRE(uv.y >= 0.0f);
        REQUIRE(std::max(uv.x, uv.y) <= 1.0f);
    }
}

TEST("a game carries one cooked file of a mesh and of each of its levels: with charts where a world holds it fixed, and else without") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/box.obj", boxText(1.0f));
    writeText(root / "assets/box.obj.import", R"({"lods": {"mesh0": [0.5]}})");
    writeText(root / "assets/ball.obj", boxText(2.0f));
    writeText(root / "assets/wall.material", "{}");
    const std::string ball = "assets/ball.obj:mesh0";
    // The first world only moves the box, so it is cooked there without charts.
    for (const bool movable : {true, false}) {
        World author;
        const MaterialHandle wall = author.resources.add(MaterialAsset{}, "assets/wall.material");
        for (const std::string& name : {BOX, ball}) {
            Mesh draw;
            draw.mesh     = author.resources.add(MeshAsset{}, name);
            draw.material = wall;
            draw.movable  = movable || name == ball;
            author.scene.add(author.scene.createEntity(), draw);
        }
        const fs::path file = root / Roots::Folder::scenes / (movable ? "a.json" : "b.json");
        fs::create_directories(file.parent_path());
        REQUIRE(SceneSerializer::save(author.scene, author.resources, file.string()));
    }
    Project project;
    project.entryScene = "scenes/a.json";
    const std::optional<Cook::CookedGame> game = Cook::cookGame(project);
    REQUIRE(game);
    std::vector<std::string> meshes;
    for (const TableRow& row : game->rows) {
        if (row.kind == AssetType::Mesh) meshes.push_back(row.name + " " + row.use);
    }
    // No world names the level, which comes with its mesh.
    const std::string level = AssetName::level(BOX, 1);
    CHECK(meshes == (std::vector<std::string>{ball + " ", BOX + " " + LIGHTMAP_USE, level + " " + LIGHTMAP_USE}));

    // A box has no triangle to spare, with charts or without.
    CHECK(countInLog(level + " is never drawn") == 1);
    CHECK(countInLog(level + " with lightmap coordinates is never drawn") == 1);
}
