// An asset's name is its file's path from the project's root, and a part when the file holds many.

#include <cstdio>
#include <filesystem>
#include <optional>
#include <vector>

#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "resource/asset_type.h"

#include "harness/check.h"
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
    CHECK(AssetName::level(AssetName::mesh("assets/crate.glb", 0), 1) == "assets/crate.glb:mesh0:lod1");
    CHECK(AssetName::levelSource("assets/crate.glb:mesh0:lod1") == "assets/crate.glb:mesh0");
    CHECK(AssetName::levelSource("assets/crate.glb:mesh0").empty());
    CHECK(AssetName::settingsOf("assets/rock.png") == "assets/rock.png.import");
    CHECK(AssetName::isModel("assets/crate.FBX"));
    CHECK(!AssetName::isModel("assets/rock.png"));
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
