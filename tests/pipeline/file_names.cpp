// Names that are not UTF-8 are left out or refused with a message, and everything beside them cooks.

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cook/cook.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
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

TEST("a name that is not UTF-8 is said, and all that does not need it cooks") {
    const fs::path root = openCookingProject();
    AssetFolder& folder = AssetFolder::project();
    const std::string material = R"({"roughness": 0.25})";
    Gltf gltf = painted("caf%E9.png");
    gltf.doc["nodes"][0]["name"] = "LATIN";
    std::string text = gltf.text();
    text.replace(text.find("\"LATIN\""), 7, "\"ch\xe9ne\"");
    writeText(root / "assets/crate.gltf", text);
    writeText(root / "assets/wall.material", material);
    // A Windows name is UTF-16, so no file there can have such a name.
#if !defined(_WIN32)
    writeText(root / "assets/caf\xe9.material", material);
    writeText(root / "assets/d\xe9pot/floor.material", material);
#endif

    CHECK(Cook::cookFolder(folder));
    CHECK(Cook::cookFolder(folder));
    CHECK(countInLog("it names the image 'caf\xEF\xBF\xBD.png', which is not UTF-8") == 1);
    const auto model = loadSourceModel((root / "assets/crate.gltf").string(), "assets/crate.gltf");
    REQUIRE(model);
    CHECK(std::any_of(model->nodes.begin(), model->nodes.end(), [](const SourceNode& node) {
        return node.name == "ch\xEF\xBF\xBDne";
    }));
    // The next session reads the saved table.
    folder.saveChanges();
    folder.open();
    std::vector<std::string> cooked;
    for (const TableRow& row : folder.rows()) cooked.push_back(row.name);
    CHECK(cooked == std::vector<std::string>{
        "assets/crate.gltf:mat0",
        "assets/crate.gltf:mesh0",
        "assets/wall.material",
    });

#if !defined(_WIN32)
    CHECK(countInLog("its name is not UTF-8") == 2);
    CHECK(countInLog("'caf\xEF\xBF\xBD.material' in") == 1);
    CHECK(listFiles(root / "assets", Walk::Tree) == std::vector<fs::path>{
        root / "assets/crate.gltf",
        root / "assets/wall.material",
    });
    CHECK(listFolders(root / "assets", Walk::Tree) == std::vector<fs::path>{});

    // A model cannot do without its buffer, and what cooks after it is still saved.
    json split = gltf.doc;
    split["buffers"] = {{{"byteLength", gltf.bin.size()}, {"uri", "caf%E9.bin"}}};
    writeText(root / "assets/split.gltf", split.dump());
    writeText(root / "assets/caf\xe9.bin", gltf.bin);
    CHECK(!Cook::cookFile(folder, "assets/split.gltf"));
    CHECK(countInLog("it reads 'caf\xEF\xBF\xBD.bin', whose name is not UTF-8") == 1);
    writeText(root / "assets/floor.material", material);
    CHECK(Cook::cookFile(folder, "assets/floor.material"));
    folder.saveChanges();
    folder.open();
    CHECK(folder.contains("assets/floor.material"));

    fs::rename(root / "assets/caf\xe9.bin", root / "assets/cafe.bin");
    split["buffers"][0]["uri"] = "cafe.bin";
    writeText(root / "assets/split.gltf", split.dump());
    CHECK(Cook::cookFile(folder, "assets/split.gltf"));
#endif
}
