// The engine's own files, whose assets are hidden and named by their full paths.

#include <filesystem>
#include <optional>
#include <string>

#include "engine_defaults.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

TEST("an engine shape loads from the engine's folder, hidden under its full path, and a project's file of that name stays the project's") {
    const fs::path root = openCookingProject();
    AssetFolder& engine = AssetFolder::engine();
    engine.open();
    const std::string cube = AssetName::mesh(EngineDefaults::Shapes::CUBE, 0);
    REQUIRE(fs::exists(engine.resolve(EngineDefaults::Shapes::CUBE)));
    CHECK(engine.root() == Roots::engineRoot());

    // The project's file at the same path holds another shape.
    Gltf gltf;
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}))}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / EngineDefaults::Shapes::CUBE, gltf.binary());

    ResourceManager resources;
    const MeshHandle ours   = loadAsset<MeshAsset>(cube, Loader::engine(resources));
    const MeshHandle theirs = loadAsset<MeshAsset>(cube, resources);
    REQUIRE(ours);
    REQUIRE(theirs);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(ours != theirs);
    CHECK(resources.get(ours).isHidden());
    CHECK(!resources.get(theirs).isHidden());
    CHECK(resources.get(ours).name() == (Roots::engineRoot() / cube).generic_string());
    CHECK(resources.get(theirs).name() == cube);
    CHECK_NEAR(resources.get(ours).bounds.max, glm::vec3(0.5f), 1e-4f);
    CHECK_NEAR(resources.get(theirs).bounds.max, glm::vec3(2.0f), 1e-4f);
    CHECK(resources.findByName<MeshAsset>(cube) == theirs);
    CHECK(loadAsset<MeshAsset>(cube, Loader::engine(resources)) == ours);
    CHECK(loadAsset<MeshAsset>(cube, resources) == theirs);

    const std::optional<TableRow> engineRow  = engine.find(cube, "");
    const std::optional<TableRow> projectRow = AssetFolder::project().find(cube, "");
    REQUIRE(engineRow);
    REQUIRE(projectRow);
    const fs::path projectCooked = AssetFolder::project().cookedFile(projectRow->cooked).parent_path();
    CHECK(engine.cookedFile(engineRow->cooked).parent_path() == Roots::engineCooked());
    CHECK(projectCooked == root / Roots::Folder::cooked);

    // They belong to this build, and every build shares the source folder.
    CHECK(Roots::engineCooked() != Roots::engineRoot() / Roots::Folder::cooked);
}
