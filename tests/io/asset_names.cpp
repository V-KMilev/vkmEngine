// An asset's name is its file's path from the project's root, and a part when the file holds many.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "ecs/component/render/lod.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

TEST("a name is a file's path and a part, and its kind comes from the file's extension and the part") {
    CHECK(AssetName::fileOf("assets/crate.glb:mesh0:lod1") == "assets/crate.glb");
    CHECK(AssetName::partOf("assets/crate.glb:mesh0:lod1") == "mesh0:lod1");
    CHECK(AssetName::fileOf("assets/rock.png") == "assets/rock.png");
    CHECK(AssetName::partOf("assets/rock.png").empty());

    struct Named {
        const char*              name;
        std::optional<AssetType> kind;
    };
    const std::vector<Named> names = {
        {"assets/rock.png", AssetType::Texture},
        {"assets/Rock.JPEG", AssetType::Texture},
        {"assets/chime.wav", AssetType::AudioClip},
        {"assets/stone.material", AssetType::Material},
        {"assets/cove.terrain", AssetType::Terrain},
        {"assets/crate.glb:mesh0", AssetType::Mesh},
        {"assets/crate.glb:mesh12:lod1", AssetType::Mesh},
        {"assets/crate.glb:mesh0:lod1:lod2", AssetType::Mesh},
        {"assets/crate.FBX:mat3", AssetType::Material},
        {"assets/crate.gltf:skeleton", AssetType::Skeleton},
        {"assets/crate.obj:clip0", AssetType::AnimationClip},
        {"assets/crate.glb:img2", AssetType::Texture},
        // None of these names an asset: a model without a part, a part that no kind has, a level of something other than a mesh, and a part of a file that holds one asset.
        {"assets/crate.glb", std::nullopt},
        {"assets/crate.glb:mesh", std::nullopt},
        {"assets/crate.glb:meshx", std::nullopt},
        {"assets/crate.glb:bone0", std::nullopt},
        {"assets/crate.glb:mat0:lod1", std::nullopt},
        {"assets/rock.png:mesh0", std::nullopt},
        {"assets/rock.png.import", std::nullopt},
        {"assets/notes.txt", std::nullopt},
        {"mesh:cube", std::nullopt},
    };
    for (const Named& named : names) {
        std::printf("  %s\n", named.name);
        CHECK(AssetName::kindOf(named.name) == named.kind);
    }

    CHECK(AssetName::mesh("assets/crate.glb", 2) == "assets/crate.glb:mesh2");
    CHECK(AssetName::material("assets/crate.glb", 1) == "assets/crate.glb:mat1");
    CHECK(AssetName::skeleton("assets/crate.glb") == "assets/crate.glb:skeleton");
    CHECK(AssetName::clip("assets/crate.glb", 0) == "assets/crate.glb:clip0");
    CHECK(AssetName::image("assets/crate.glb", 3) == "assets/crate.glb:img3");
    CHECK(LOD::levelName(AssetName::mesh("assets/crate.glb", 0), 1) == "assets/crate.glb:mesh0:lod1");
    CHECK(AssetName::settingsOf("assets/rock.png") == "assets/rock.png.import");
    CHECK(AssetName::isModel("assets/crate.FBX"));
    CHECK(!AssetName::isModel("assets/rock.png"));
}

TEST("a name loads because its file is there, cooked on the way, with nothing written beside the art") {
    const fs::path root = openCookingProject();
    writeImage(root / "assets/rock.png", 2, 2, 4, std::vector<uint8_t>(16, 200));
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));

    ResourceManager resources;
    const TextureHandle rock = loadTexture("assets/rock.png", {}, resources);
    const MeshHandle    box  = loadAsset<MeshAsset>("assets/box.obj:mesh0", resources);
    REQUIRE(rock);
    REQUIRE(box);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(rock).params.width == 2);
    CHECK(resources.get(box).indices.size() == 36u);

    std::vector<std::string> written;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const std::string file = entry.path().lexically_relative(root).generic_string();
        const std::string top  = file.substr(0, file.find('/'));
        if (entry.is_regular_file() && top != Roots::Folder::cooked) written.push_back(file);
    }
    std::sort(written.begin(), written.end());
    CHECK(written == std::vector<std::string>{"assets/box.obj", "assets/rock.png"});

    fs::remove(root / "assets/rock.png");
    ResourceManager next;
    CHECK(!loadTexture("assets/rock.png", {}, next));
    CHECK(countInLog("its file assets/rock.png is not there") == 1);
    CHECK(next.countOfType<TextureAsset>() == 0u);
}

TEST("a path under the project is named relative to it, so a project moved or cloned elsewhere still resolves") {
    const fs::path root = openProject("game");
    CHECK(Roots::toProjectRelative((root / "art" / "rock.glb").string()) == "art/rock.glb");
    CHECK(Roots::toProjectRelative((root / "art" / ".." / "art" / "rock.glb").string()) == "art/rock.glb");
    CHECK(Roots::toProjectRelative("art/rock.glb") == "art/rock.glb");
    // A path outside the project stays absolute. A folder whose name starts with dots is inside.
    const fs::path outside = scratch() / "elsewhere" / "rock.glb";
    CHECK(Roots::toProjectRelative(outside.string()) == outside.generic_string());
    CHECK(Roots::toProjectRelative((root / "..cache" / "a.png").string()) == "..cache/a.png");

    CHECK(Roots::resolveProjectPath("art/rock.glb") == root / "art" / "rock.glb");
    const fs::path moved = openProject("moved");
    CHECK(Roots::resolveProjectPath("art/rock.glb") == moved / "art" / "rock.glb");
    CHECK(Roots::resolveProjectPath(outside.string()) == outside);
    AssetFolder::project().open();
    CHECK(AssetFolder::project().resolve("art/rock.glb") == moved / "art" / "rock.glb");
    CHECK(AssetFolder::project().tableFile().parent_path() == moved / Roots::Folder::cooked);
}
