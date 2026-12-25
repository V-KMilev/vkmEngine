// The settings file beside an asset, `<file>.import`.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cook/import_settings.h"
#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

TextureAsset loadedTexture(const std::string& name) {
    ResourceManager resources;
    const TextureHandle texture = loadTexture(name, {}, resources);
    REQUIRE(texture);
    REQUIRE(awaitAsyncLoads(resources));
    return resources.get(texture);
}

size_t trianglesOf(const std::string& name) {
    ResourceManager resources;
    const MeshHandle mesh = loadAsset<MeshAsset>(name, resources);
    REQUIRE(mesh);
    REQUIRE(awaitAsyncLoads(resources));
    return resources.get(mesh).indices.size() / 3;
}

std::string swayGltf() {
    Gltf gltf;
    gltf.add("nodes", {{"name", "root"}, {"children", {1}}});
    gltf.add("nodes", {{"name", "hip"}, {"children", {2}}});
    gltf.add("nodes", {{"name", "spine"}, {"translation", {0.0, 1.0, 0.0}}});
    gltf.add("scenes", {{"nodes", {0}}});
    const float half = std::sqrt(0.5f);
    nlohmann::json samplers = nlohmann::json::array();
    samplers.push_back({{"input", gltf.floats({0.0f, 1.0f})},
                        {"output", gltf.vec4s({{0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, half, half}})}});
    gltf.add("animations", {
        {"name", "sway"},
        {"samplers", samplers},
        {"channels", {{{"sampler", 0}, {"target", {{"node", 2}, {"path", "rotation"}}}}}},
    });
    return gltf.text();
}

} // namespace

TEST("an image with no settings file repeats, filters and keeps its mips, and its settings say clamp, nearest or none") {
    const fs::path root = openCookingProject();
    const std::vector<uint8_t> pixels(8 * 8 * 4, 120);
    for (const char* name : {"plain", "clamped", "mirrored", "bordered", "pixel"}) {
        writeImage(root / Roots::Folder::assets / (std::string(name) + ".png"), 8, 8, 4, pixels);
    }
    writeText(root / "assets/clamped.png.import", R"({"wrap": "clamp"})");
    writeText(root / "assets/mirrored.png.import", R"({"wrap": "mirror"})");
    writeText(root / "assets/bordered.png.import", R"({"wrap": "border"})");
    writeText(root / "assets/pixel.png.import", R"({"filter": "nearest", "mips": false})");

    const TextureAsset plain = loadedTexture("assets/plain.png");
    CHECK(plain.params.wrapS == TextureWrapMode::Repeat);
    CHECK(plain.params.wrapT == TextureWrapMode::Repeat);
    CHECK(plain.params.filterOverride == TextureFilterOverride::None);
    CHECK(plain.params.mipLevels == 4);
    CHECK(loadedTexture("assets/clamped.png").params.wrapS == TextureWrapMode::ClampToEdge);
    CHECK(loadedTexture("assets/clamped.png").params.wrapT == TextureWrapMode::ClampToEdge);
    CHECK(loadedTexture("assets/mirrored.png").params.wrapS == TextureWrapMode::MirroredRepeat);
    CHECK(loadedTexture("assets/bordered.png").params.wrapS == TextureWrapMode::ClampToBorder);
    const TextureAsset pixel = loadedTexture("assets/pixel.png");
    CHECK(pixel.params.filterOverride == TextureFilterOverride::Nearest);
    CHECK(pixel.params.mipLevels == 1);
    CHECK(pixel.params.wrapS == TextureWrapMode::Repeat);
}

TEST("settings are written with only what is not a default, read back as written, and a file at its defaults is none") {
    const fs::path root = openProject();
    const fs::path rock = root / "assets/rock.glb";
    writeText(rock, "");
    ImportSettings settings;
    CHECK(settings.compress);
    CHECK(settings.toJson().empty());
    settings.wrap                     = TextureWrapMode::ClampToEdge;
    settings.filter                   = TextureFilterOverride::Nearest;
    settings.mips                     = false;
    settings.compress                 = false;
    settings.lods["mesh0"]            = {0.5f, 0.125f};
    settings.lods["mesh0:lod1"]       = {0.25f};
    settings.clips["clip0"].rig       = "assets/mannequin.glb:skeleton";
    settings.clips["clip1"].markers   = {{"step", 0.25f}, {"land", 0.75f}};
    REQUIRE(settings.writeFor(rock));
    const json written = parseJson(readText(root / "assets/rock.glb.import"));
    CHECK(written == settings.toJson());
    CHECK(written.at("wrap") == "clamp");
    CHECK(written.at("compress") == false);
    CHECK(!written.at("clips").at("clip0").contains("markers"));

    const ImportSettings read = ImportSettings::of(rock);
    CHECK(read.toJson() == written);
    CHECK(!read.compress);
    CHECK(read.lods == settings.lods);
    CHECK(read.clips.at("clip0").rig == "assets/mannequin.glb:skeleton");
    REQUIRE(read.clips.at("clip1").markers.size() == 2u);
    CHECK(read.clips.at("clip1").markers[1].name == "land");

    REQUIRE(ImportSettings{}.writeFor(rock));
    CHECK(!fs::exists(root / "assets/rock.glb.import"));
    CHECK(ImportSettings::of(rock).toJson().empty());
}

TEST("a settings file that does not parse, or holds no object, is neither written over nor deleted, and says so") {
    const fs::path rock = openProject() / "assets/rock.glb";
    const fs::path file = rock.string() + ".import";
    ImportSettings changed;
    changed.lods["mesh0"] = {0.5f};
    // Markers typed by hand, with a comma missing.
    for (const std::string text : {R"({"clips": {"clip0": {"markers": [{"name": "step" "time": 0.5}]}}})", "[]"}) {
        writeText(file, text);
        CHECK(!changed.writeFor(rock));
        CHECK(!ImportSettings{}.writeFor(rock));
        CHECK(readText(file) == text);
    }
    CHECK(countInLog("not written over, so mend it by hand") == 4);
}

TEST("a setting this build does not read, or a value of the wrong shape, is said naming its file and read as the default") {
    const json wrong = {
        {"wrap", "sideways"},
        {"filter", "linear"},
        {"mips", "no"},
        {"lods", {{"mesh0", {0.5, 2.0}}}},
        {"clips", {
            {"clip0", 3},
            {"clip1", {{"markers", {{{"name", 1}, {"time", 0.5}}}}}},
            {"clip2", {{"marker", {{{"name", "step"}, {"time", 0.5}}}}}},
            {"clip3", {{"markers", {{"name", "step"}, {"time", 0.5}}}}},
        }},
        {"tiling", 2},
    };
    const ImportSettings read = ImportSettings::fromJson(wrong, "assets/rock.glb");
    const ImportSettings none = ImportSettings::fromJson(json::array(), "assets/rock.png");
    EngineErrorLog errors;
    errors.collect();

    CHECK(read.wrap == TextureWrapMode::Repeat);
    CHECK(read.filter == TextureFilterOverride::None);
    CHECK(read.mips);
    CHECK(read.lods.empty());
    for (const char* clip : {"clip1", "clip2", "clip3"}) CHECK(read.clips.at(clip).markers.empty());
    CHECK(none.toJson().empty());
    REQUIRE(errors.entries().size() == 10u);
    for (const EngineErrorLog::Entry& entry : errors.entries()) {
        CHECK(entry.message.find("read as its default") != std::string::npos);
    }
    CHECK(errors.entries()[0].source == "assets/rock.glb.import");
    CHECK(errors.entries()[9].source == "assets/rock.png.import");
    CHECK(countInLog("'tiling' is no setting") == 1);
    CHECK(countInLog("'marker' of clip2 is no setting") == 1);
    CHECK(countInLog("the markers of clip3 are") == 1);
}

TEST("a model's settings make levels of its meshes, and of a level, as parts named after what they are made from") {
    const fs::path root = openCookingProject();
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, root / "assets/rock.glb");
    writeText(root / "assets/rock.glb.import", R"({"lods": {"mesh0": [0.5, 0.125], "mesh0:lod1": [0.5], "mesh5": [0.5]}})");

    const size_t base   = trianglesOf("assets/rock.glb:mesh0");
    const size_t first  = trianglesOf("assets/rock.glb:mesh0:lod1");
    const size_t second = trianglesOf("assets/rock.glb:mesh0:lod2");
    const size_t ofHalf = trianglesOf("assets/rock.glb:mesh0:lod1:lod1");
    CHECK(first < base);
    CHECK(second < first);
    CHECK(ofHalf < first);
    CHECK(AssetFolder::project().namesOf(AssetType::Mesh) == std::vector<std::string>{
        "assets/rock.glb:mesh0",
        "assets/rock.glb:mesh0:lod1",
        "assets/rock.glb:mesh0:lod1:lod1",
        "assets/rock.glb:mesh0:lod2",
    });
    CHECK(countInLog("its levels of 'mesh5' name no mesh of the file") == 1);
}

TEST("a clip's settings bind it to a rig in another file and carry its markers, and a change to that rig cooks it again") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/bot.gltf", riggedGltf());
    writeText(root / "assets/sway.gltf", swayGltf());

    ResourceManager unbound;
    CHECK(!loadAsset<AnimationClipAsset>("assets/sway.gltf:clip0", unbound));
    CHECK(countInLog("the file has no rig of its own, and its settings name none") == 1);

    const char* settings = R"({"clips": {"clip0": {"rig": "assets/bot.gltf:skeleton", "markers": [{"name": "step", "time": 0.5}]}, "sway": {"markers": []}}})";
    writeText(root / "assets/sway.gltf.import", settings);
    ResourceManager resources;
    const AnimationClipHandle sway = loadAsset<AnimationClipAsset>("assets/sway.gltf:clip0", resources);
    REQUIRE(sway);
    const AnimationClipAsset& clip = resources.get(sway);
    CHECK(clip.skeleton == "assets/bot.gltf:skeleton");
    CHECK(clip.bones.size() == 2u);
    CHECK(findClipFault(clip).empty());
    REQUIRE(clip.markers.size() == 1u);
    CHECK(clip.markers[0].name == "step");
    CHECK(clip.markers[0].time == 0.5f);
    CHECK(countInLog("its settings of 'sway' name no clip of the file") == 1);

    // The clip's cook read the rig's file too, so a change to it makes the clip stale.
    AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> row = folder.find("assets/sway.gltf:clip0", "");
    REQUIRE(row);
    CHECK(std::count(row->inputs.begin(), row->inputs.end(), "assets/bot.gltf") == 1);
    CHECK(folder.isCurrent(*row));
    saveAgain(root / "assets/bot.gltf", [&] { writeText(root / "assets/bot.gltf", riggedGltf() + "\n"); });
    CHECK(!folder.isCurrent(*row));
}
