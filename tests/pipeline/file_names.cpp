// Names that are not UTF-8 are left out or refused with a message, and everything beside them cooks.

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "base/utf8.h"
#include "cook/cook.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/json/json_file.h"
#include "io/list_files.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

Gltf painted(const std::string& uri) {
    Gltf gltf;
    gltf.add("images", {{"uri", uri}});
    gltf.add("textures", {{"source", 0}});
    gltf.add("materials", {{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}});
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}), 0)}});
    gltf.add("scenes", {{"nodes", {0}}});
    return gltf;
}

} // namespace

TEST("a model's image and node whose names are not UTF-8 are said and named with a replacement, and the model cooks") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    Gltf gltf = painted("caf%E9.png");
    gltf.doc["nodes"][0]["name"] = "LATIN";
    std::string text = gltf.text();
    text.replace(text.find("\"LATIN\""), 7, "\"ch\xe9ne\"");
    writeText(root / "assets/crate.gltf", text);

    CHECK(Cook::cookFile(folder, "assets/crate.gltf"));
    CHECK(countInLog("it names the image 'caf\xEF\xBF\xBD.png', which is not UTF-8") == 1);
    CHECK(folder.contains("assets/crate.gltf:mesh0"));
    CHECK(folder.contains("assets/crate.gltf:mat0"));
    const auto model = loadSourceModel((root / "assets/crate.gltf").string(), "assets/crate.gltf");
    REQUIRE(model);
    CHECK(std::any_of(model->nodes.begin(), model->nodes.end(), [](const SourceNode& node) {
        return node.name == "ch\xEF\xBF\xBDne";
    }));
    // The next session reads the saved table.
    folder.open();
    CHECK(folder.contains("assets/crate.gltf:mat0"));
}

TEST("a name that is not UTF-8 is no asset's, and none is cooked by it") {
    openCookingProject();
    const std::string picture = "assets/caf\xe9.png";
    const std::string model   = "assets/caf\xe9.glb";
    CHECK(!AssetName::kindOf(picture));
    CHECK(!AssetName::kindOf(model + ":mesh0"));
    CHECK(!AssetName::isModel(model));
    CHECK(!Cook::cookAsset(AssetFolder::project(), AssetType::Texture, picture, {}));
    CHECK(AssetFolder::project().rows().empty());
}

// A Windows name is UTF-16, so no file there can have such a name.
#if !defined(_WIN32)

TEST("a file and a folder whose names are not UTF-8 are left out of a folder's cook, each said once, and the rest cooks") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string material = R"({"roughness": 0.25})";
    writeText(root / "assets/wall.material", material);
    writeText(root / "assets/caf\xe9.material", material);
    writeText(root / "assets/d\xe9pot/floor.material", material);

    CHECK(Cook::cookFolder(folder));
    CHECK(Cook::cookFolder(folder));
    const std::vector<TableRow> rows = folder.rows();
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].name == "assets/wall.material");
    CHECK(countInLog("its name is not UTF-8") == 2);
    CHECK(countInLog("'caf\xEF\xBF\xBD.material' in") == 1);
    CHECK(listFiles(root / "assets", Walk::Tree) == std::vector<fs::path>{root / "assets/wall.material"});
    CHECK(listFolders(root / "assets", Walk::Tree) == std::vector<fs::path>{});
    CHECK(parseJson(readText(folder.tableFile())).at("assets").size() == 1);
}

TEST("a model whose buffer's file is not named in UTF-8 does not cook, said, and leaves the table to the rest") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const Gltf gltf = painted("wall.png");
    json document = gltf.doc;
    document["buffers"] = {{{"byteLength", gltf.bin.size()}, {"uri", "caf%E9.bin"}}};
    writeText(root / "assets/crate.gltf", document.dump());
    writeText(root / "assets/caf\xe9.bin", gltf.bin);
    CHECK(!Cook::cookFile(folder, "assets/crate.gltf"));
    CHECK(countInLog("it reads 'caf\xEF\xBF\xBD.bin', whose name is not UTF-8") == 1);

    writeText(root / "assets/wall.material", R"({"roughness": 0.25})");
    CHECK(Cook::cookFile(folder, "assets/wall.material"));
    folder.open();
    CHECK(folder.contains("assets/wall.material"));

    fs::rename(root / "assets/caf\xe9.bin", root / "assets/cafe.bin");
    document["buffers"][0]["uri"] = "cafe.bin";
    writeText(root / "assets/crate.gltf", document.dump());
    CHECK(Cook::cookFile(folder, "assets/crate.gltf"));
}

#endif
