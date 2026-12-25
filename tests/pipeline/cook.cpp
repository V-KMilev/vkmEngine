// The cook, run as the editor and vkm_cook run it.

#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include "vkm_platform/process/this_process.h"

#include "base/fnv1a.h"
#include "cook/cook.h"
#include "cook/font/font_bake.h"
#include "cook/game_cook.h"
#include "cook/mesh_gpu_order.h"
#include "cook/texture/texture_bake.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "import/model/model_import.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/engine_assets.h"
#include "io/asset/terrain_file.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "mesh/lightmap_unwrap.h"
#include "mesh/mesh_decimate.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/art.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/gltf.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Audio;
using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::vector<uint8_t> wallTexels(int shift) {
    std::vector<uint8_t> out;
    for (int i = 0; i < 64; ++i) {
        out.insert(out.end(), {uint8_t(i * 4 + shift), uint8_t(255 - i * 3), uint8_t(i * 7 % 256), 255});
    }
    return out;
}

std::vector<int16_t> chimeSamples() {
    std::vector<int16_t> out(2 * 200);
    for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<int16_t>(i * 151 % 30000 - 15000);
    return out;
}

fs::path cookedOf(const std::string& name, const std::string& use = {}) {
    const AssetFolder& folder = AssetFolder::project();
    const std::optional<TableRow> row = folder.find(name, use);
    REQUIRE(row);
    return folder.cookedFile(row->cooked);
}

struct CookedProject {
    struct Item {
        AssetType   type;
        std::string name;
        std::string use;  ///< How a texture is read, spelled out. Empty for every other kind.
    };

    fs::path          root;
    std::vector<Item> items;

    CookedProject() {
        root = openCookingProject();
        writeImage(root / "assets/wall.png", 8, 8, 4, wallTexels(0));
        writeWav(root / "assets/chime.wav", 22050, 2, chimeSamples());
        writeText(root / "assets/rig.gltf", riggedGltf());
        writeText(root / "assets/rig.gltf.import", R"({"clips": {"clip0": {"markers": [{"name": "step", "time": 0.5}]}}})");
        writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
        writeText(root / "assets/wall.material", R"({"roughness": 0.25, "textures": {"albedo": "assets/wall.png"}})");
        items = {
            {AssetType::Texture, "assets/wall.png", "Color"},
            {AssetType::Material, "assets/wall.material", ""},
            {AssetType::Mesh, "assets/box.obj:mesh0", ""},
            {AssetType::Mesh, "assets/rig.gltf:mesh0", ""},
            {AssetType::AudioClip, "assets/chime.wav", ""},
            {AssetType::Skeleton, "assets/rig.gltf:skeleton", ""},
            {AssetType::AnimationClip, "assets/rig.gltf:clip0", ""},
        };
        ResourceManager resources;
        loadAll(resources);
    }

    void loadAll(ResourceManager& resources) const {
        for (const Item& item : items) CHECK(loadAsset(item.type, item.name, resources));
        CHECK(awaitAsyncLoads(resources));
    }
};

// Moves every cooked file's write time an hour back, so a file written again shows a different one.
std::map<fs::path, fs::file_time_type> markFiles(const fs::path& root) {
    std::map<fs::path, fs::file_time_type> marks;
    for (const auto& entry : fs::recursive_directory_iterator(root / Roots::Folder::cooked)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".vkmc") continue;
        const fs::file_time_type back = fs::last_write_time(entry.path()) - std::chrono::hours(1);
        fs::last_write_time(entry.path(), back);
        marks[entry.path()] = back;
    }
    return marks;
}

std::vector<std::string> touched(const std::map<fs::path, fs::file_time_type>& marks) {
    std::vector<std::string> out;
    for (const auto& [path, mark] : marks) {
        std::error_code ec;
        const bool rewritten = !fs::exists(path, ec) || fs::last_write_time(path) != mark;
        if (rewritten) out.push_back(path.filename().string());
    }
    return out;
}

std::string sphereObj(float radius) {
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    std::string obj;
    for (const Vertex& v : sphere.vertices) {
        const glm::vec3 p = v.position * radius;
        obj += "v " + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.z) + "\n";
        obj += "vn " + std::to_string(v.normal.x) + " " + std::to_string(v.normal.y) + " "
            + std::to_string(v.normal.z) + "\n";
        obj += "vt " + std::to_string(v.uv.x) + " " + std::to_string(v.uv.y) + "\n";
    }
    for (size_t i = 0; i < sphere.indices.size(); i += 3) {
        obj += "f";
        for (size_t k = 0; k < 3; ++k) {
            const std::string at = std::to_string(sphere.indices[i + k] + 1);
            obj += " " + at + "/" + at + "/" + at;
        }
        obj += "\n";
    }
    return obj;
}

size_t filesUnder(const fs::path& dir) {
    size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) count += entry.is_regular_file();
    return count;
}

std::vector<uint8_t> loadedPixels(const std::string& name) {
    ResourceManager resources;
    const TextureHandle texture = loadTexture(name, {}, resources);
    REQUIRE(texture);
    REQUIRE(awaitAsyncLoads(resources));
    return resources.get(texture).pixelData;
}

MeshAsset loadedMesh(const std::string& name) {
    ResourceManager resources;
    const MeshHandle mesh = loadAsset<MeshAsset>(name, resources);
    REQUIRE(mesh);
    REQUIRE(awaitAsyncLoads(resources));
    return resources.get(mesh);
}

std::string paintedGltf(float red) {
    Gltf gltf;
    const int material = gltf.add("materials", {
        {"name", "paint"},
        {"pbrMetallicRoughness", {{"baseColorFactor", {red, 0.5, 0.25, 1.0}}}},
    });
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}), material)}});
    gltf.add("scenes", {{"nodes", {0}}});
    return gltf.text();
}

std::string boxesGltf(int count) {
    Gltf gltf;
    std::vector<int> nodes;
    for (int i = 0; i < count; ++i) {
        const glm::vec3 at(2.0f * static_cast<float>(i), 0.0f, 0.0f);
        nodes.push_back(gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(at, at + glm::vec3(1.0f)))}}));
    }
    gltf.add("scenes", {{"nodes", nodes}});
    return gltf.text();
}

} // namespace

TEST("a load cooks each asset's file into a cooked file and a row, and loading it all again writes none") {
    CookedProject project;
    AssetFolder& folder = AssetFolder::project();
    CHECK(fs::exists(folder.tableFile()));
    for (const auto& [type, name, use] : project.items) {
        std::printf("  %s\n", name.c_str());
        const std::optional<TableRow> row = folder.find(name, use);
        REQUIRE(row);
        CHECK(row->kind == type);
        CHECK(AssetCook::isCookedCurrent(type, folder.cookedFile(row->cooked)));
    }
    CHECK(folder.find("assets/wall.material", "")->inputs == std::vector<std::string>{"assets/wall.material"});
    CHECK(folder.find("assets/rig.gltf:clip0", "")->inputs
          == std::vector<std::string>{"assets/rig.gltf", "assets/rig.gltf.import"});

    const size_t cookedFiles = filesUnder(project.root / Roots::Folder::cooked);
    const auto marks = markFiles(project.root);
    ResourceManager again;
    project.loadAll(again);
    const char* const files[] = {
        "assets/rig.gltf",
        "assets/box.obj",
        "assets/chime.wav",
        "assets/wall.material"
    };
    for (const char* file : files) CHECK(Cook::cookFile(folder, file));
    CHECK(touched(marks).empty());
    CHECK(filesUnder(project.root / Roots::Folder::cooked) == cookedFiles);
}

TEST("what a cook wrote loads in a fresh graph as the assets its files make") {
    CookedProject project;
    ResourceManager loaded;
    project.loadAll(loaded);

    const TextureHandle wallHandle = loaded.findByName<TextureAsset>("assets/wall.png");
    REQUIRE(wallHandle);
    const TextureAsset& wall = loaded.get(wallHandle);
    CHECK(wall.params.internalFormat == TextureInternalFormat::BC7SRGBA);
    CHECK(wall.params.mipLevels == 4);
    CHECK(wall.params.wrapS == TextureWrapMode::Repeat);
    const MaterialAsset& material = loaded.get(loaded.findByName<MaterialAsset>("assets/wall.material"));
    CHECK(material.albedoTexture == wallHandle);
    CHECK(material.roughness == 0.25f);

    const std::shared_ptr<const SourceModel> model =
        loadSourceModel((project.root / "assets/rig.gltf").string(), "assets/rig.gltf");
    REQUIRE(model);
    MeshAsset built = buildMesh(*model, "assets/rig.gltf", 0, buildRig(*model, "assets/rig.gltf"));
    optimizeMeshForGpu(built);
    const MeshHandle bodyHandle = loaded.findByName<MeshAsset>("assets/rig.gltf:mesh0");
    REQUIRE(bodyHandle);
    const MeshAsset& body = loaded.get(bodyHandle);
    CHECK(body.vertices.size() == built.vertices.size());
    CHECK(body.indices.size() == built.indices.size());
    CHECK(body.bounds.min == built.bounds.min);
    CHECK(body.bounds.max == built.bounds.max);
    CHECK(body.skin.size() == built.skin.size());
    CHECK(body.skeleton == "assets/rig.gltf:skeleton");
    CHECK(body.lightmapUVs.size() == built.lightmapUVs.size());
    const MeshAsset& box = loaded.get(loaded.findByName<MeshAsset>("assets/box.obj:mesh0"));
    CHECK(box.indices.size() == 36u);
    CHECK(box.lightmapUVs.empty());

    const AudioClipAsset& chime = loaded.get(loaded.findByName<AudioClipAsset>("assets/chime.wav"));
    CHECK(chime.samples() == chimeSamples());
    CHECK(chime.sampleRate() == 22050);
    const SkeletonAsset& rig = loaded.get(loaded.findByName<SkeletonAsset>("assets/rig.gltf:skeleton"));
    CHECK(rig.bones.size() == 2);
    const AnimationClipHandle swayHandle = loaded.findByName<AnimationClipAsset>("assets/rig.gltf:clip0");
    REQUIRE(swayHandle);
    const AnimationClipAsset& sway = loaded.get(swayHandle);
    CHECK(sway.duration == 1.0f);
    CHECK(sway.skeleton == "assets/rig.gltf:skeleton");
    REQUIRE(sway.markers.size() == 1);
    CHECK(sway.markers[0].name == "step");
    CHECK(sway.markers[0].time == 0.5f);
}

TEST("a host that cooks nothing reads a package's table and cooked files, and names what it lacks") {
    CookedProject project;
    AssetFolder& folder  = AssetFolder::project();
    const fs::path chime = cookedOf("assets/chime.wav");

    // Only what a package carries: the cooked files and a table without stamps.
    REQUIRE(AssetFolder::writeTable(folder.rows(), folder.tableFile()));
    CHECK(!parseJson(readText(folder.tableFile())).contains("stamps"));
    fs::remove_all(project.root / Roots::Folder::assets);
    fs::remove(chime);

    openAsRuntime();
    ResourceManager loaded;
    CHECK(loadAsset(AssetType::Material, "assets/wall.material", loaded));
    CHECK(loadAsset(AssetType::Skeleton, "assets/rig.gltf:skeleton", loaded));
    CHECK(loadAsset(AssetType::Mesh, "assets/rig.gltf:mesh0", loaded));
    CHECK(!loadAsset(AssetType::AudioClip, "assets/chime.wav", loaded));
    CHECK(!loadAsset(AssetType::Texture, "assets/gone.png", loaded));
    REQUIRE(awaitAsyncLoads(loaded));
    const TextureHandle wall = loaded.findByName<TextureAsset>("assets/wall.png");
    REQUIRE(wall);
    CHECK(loaded.get(loaded.findByName<MaterialAsset>("assets/wall.material")).albedoTexture == wall);
    CHECK(loaded.get(wall).params.mipLevels == 4);
    CHECK(loaded.get(loaded.findByName<MeshAsset>("assets/rig.gltf:mesh0")).indices.size() == 36);
    CHECK(countInLog("'assets/chime.wav': its cooked file could not be read") == 1);
    CHECK(countInLog("is not in the asset table") == 1);
}

TEST("an image saved again with other pixels is cooked again by the next load where a host cooks, and read as cooked where none does") {
    const fs::path root = openCookingProject();
    const fs::path wall = root / "assets/wall.png";
    writeImage(wall, 8, 8, 4, wallTexels(0));
    const std::vector<uint8_t> first = loadedPixels("assets/wall.png");

    saveAgain(wall, [&] { writeImage(wall, 8, 8, 4, wallTexels(64)); });

    openAsRuntime();
    CHECK(loadedPixels("assets/wall.png") == first);

    setCooker(&Cook::cookAsset);
    const std::vector<uint8_t> second = loadedPixels("assets/wall.png");
    CHECK(second != first);

    const fs::path fresh = scratch() / "fresh";
    writeImage(fresh / "assets/wall.png", 8, 8, 4, wallTexels(64));
    AssetFolder other(fresh, fresh / Roots::Folder::cooked);
    REQUIRE(Cook::cookAsset(other, AssetType::Texture, "assets/wall.png", TextureUse{}));
    const std::optional<TableRow> row = other.find("assets/wall.png", "Color");
    REQUIRE(row);
    TextureAsset expected;
    REQUIRE(AssetCook::readTexture(other.cookedFile(row->cooked), expected));
    CHECK(second == expected.pixelData);

    openAsRuntime();
    CHECK(loadedPixels("assets/wall.png") == second);
}

TEST("a model's material follows the model saved again with another color") {
    const fs::path root = openCookingProject();
    const fs::path file = root / "assets/crate.gltf";
    writeText(file, paintedGltf(1.0f));
    const auto albedo = [] {
        ResourceManager resources;
        const MaterialHandle paint = loadAsset<MaterialAsset>("assets/crate.gltf:mat0", resources);
        REQUIRE(paint);
        return resources.get(paint).albedo;
    };
    CHECK_NEAR(albedo(), glm::vec4(1.0f, 0.5f, 0.25f, 1.0f), 1e-6f);

    saveAgain(file, [&] { writeText(file, paintedGltf(0.125f)); });
    CHECK_NEAR(albedo(), glm::vec4(0.125f, 0.5f, 0.25f, 1.0f), 1e-6f);

    ResourceManager resources;
    Scene scene;
    REQUIRE(importModelIntoScene("assets/crate.gltf", resources, scene).ok);
    REQUIRE(awaitAsyncLoads(resources));
    int drawn = 0;
    scene.forEach<Mesh>([&](EntityId, const Mesh& mesh) {
        ++drawn;
        REQUIRE(resources.isAlive(mesh.material));
        CHECK_NEAR(resources.get(mesh.material).albedo, glm::vec4(0.125f, 0.5f, 0.25f, 1.0f), 1e-6f);
    });
    CHECK(drawn == 1);
}

TEST("an image a model carries is cooked again after the model is saved with another, though its other parts were cooked first") {
    const fs::path root = openCookingProject();
    const fs::path file = root / "assets/crate.glb";
    const auto carrying = [](int shift) {
        const std::string png = pngBytes(8, 8, 4, wallTexels(shift));
        Gltf gltf;
        const int view = gltf.view(png.data(), png.size());
        gltf.add("images", {{"bufferView", view}, {"mimeType", "image/png"}});
        gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}))}});
        gltf.add("scenes", {{"nodes", {0}}});
        return gltf.binary();
    };
    writeText(file, carrying(0));
    const std::vector<uint8_t> first = loadedPixels("assets/crate.glb:img0");

    saveAgain(file, [&] { writeText(file, carrying(64)); });
    CHECK(loadedMesh("assets/crate.glb:mesh0").vertices.size() > 0);
    const std::vector<uint8_t> second = loadedPixels("assets/crate.glb:img0");
    CHECK(second != first);

    // The same picture in a file of its own gives the same texels.
    writeImage(root / "assets/wall.png", 8, 8, 4, wallTexels(64));
    CHECK(second == loadedPixels("assets/wall.png"));
}

TEST("an image saved broken is served by no row, in this session or the next, and is reported at each load until it reads") {
    const fs::path root = openCookingProject();
    const fs::path wall = root / "assets/wall.png";
    writeImage(wall, 8, 8, 4, wallTexels(0));
    const std::vector<uint8_t> whole = loadedPixels("assets/wall.png");
    const std::string bytes = readText(wall);
    const auto loadsEmpty = [] {
        ResourceManager resources;
        const TextureHandle texture = loadTexture("assets/wall.png", {}, resources);
        return texture && !awaitAsyncLoads(resources) && resources.get(texture).pixelData.empty();
    };

    saveAgain(wall, [&] { writeText(wall, "no picture"); });
    for (size_t session = 1; session <= 2; ++session) {
        CHECK(loadsEmpty());
        CHECK(countInLog("Image 'assets/wall.png' does not decode") == session);
        // The next session reads the saved table.
        AssetFolder::project().open();
        CHECK(!AssetFolder::project().contains("assets/wall.png"));
    }

    saveAgain(wall, [&] { writeText(wall, bytes); });
    CHECK(loadedPixels("assets/wall.png") == whole);
}

TEST("a folder named as an image or a font is refused as a file that cannot be read") {
    const fs::path root = openCookingProject();
    fs::create_directories(root / "assets/odd.png");
    fs::create_directories(root / "assets/odd.ttf");
    AssetFolder& folder = AssetFolder::project();
    CHECK(!Cook::cookAsset(folder, AssetType::Texture, "assets/odd.png", {}));
    CHECK(!Cook::cookAsset(folder, AssetType::Font, "assets/odd.ttf", {}));
    CHECK(countInLog("Image 'assets/odd.png' does not decode: it cannot be") == 1);
    CHECK(countInLog("ended in an exception") == 0);
}

TEST("a load after art is saved again cooks that art again and nothing else, and the file it replaced is deleted at the end") {
    CookedProject project;
    const fs::path before = cookedOf("assets/wall.png", "Color");
    const std::string old = readText(before);
    const size_t files = filesUnder(project.root / Roots::Folder::cooked);
    const auto marks = markFiles(project.root);

    saveAgain(project.root / "assets/wall.png", [&] {
        writeImage(project.root / "assets/wall.png", 8, 8, 4, wallTexels(64));
    });
    ResourceManager loaded;
    project.loadAll(loaded);
    const fs::path after = cookedOf("assets/wall.png", "Color");
    CHECK(after != before);
    CHECK(readText(after) != old);
    CHECK(touched(marks).empty());
    CHECK(filesUnder(project.root / Roots::Folder::cooked) == files + 1);

    CHECK(AssetFolder::project().removeUnnamedCooked() == 1u);
    CHECK(touched(marks) == std::vector<std::string>{before.filename().string()});
}

TEST("a cook reports a settings file a hand edit broke, naming it, reads it as the defaults, and cooks the rest") {
    CookedProject project;
    writeText(project.root / "assets/wall.png.import", R"({"wrap": 5, "tiling": 2})");
    writeText(project.root / "assets/rig.gltf.import", R"({"clips": {"clip0": {"markers": [{"name": 1, "time": 0.5}]}}})");
    saveAgain(project.root / "assets/chime.wav", [&] {
        writeWav(project.root / "assets/chime.wav", 44100, 2, chimeSamples());
    });

    ResourceManager loaded;
    project.loadAll(loaded);
    CHECK(countInLog("assets/wall.png.import: its wrap 5 is none of repeat, mirror, clamp, border") == 1);
    CHECK(countInLog("assets/wall.png.import: 'tiling' is no setting") == 1);
    CHECK(countInLog("assets/rig.gltf.import: a marker of clip0 is") == 1);
    const TextureHandle wall = loaded.findByName<TextureAsset>("assets/wall.png");
    REQUIRE(wall);
    CHECK(loaded.get(wall).params.wrapS == TextureWrapMode::Repeat);
    CHECK(loaded.get(loaded.findByName<AnimationClipAsset>("assets/rig.gltf:clip0")).markers.empty());
    CHECK(loaded.get(loaded.findByName<AudioClipAsset>("assets/chime.wav")).sampleRate() == 44100);
}

TEST("a level of detail its file's settings ask for is made again when the mesh it is made from changes") {
    const fs::path root = openCookingProject();
    const fs::path rock = root / "assets/rock.obj";
    writeText(rock, sphereObj(1.0f));
    writeText(root / "assets/rock.obj.import", R"({"lods": {"mesh0": [0.5]}})");
    const std::string level = LOD::levelName("assets/rock.obj:mesh0", 1);

    const MeshAsset base  = loadedMesh("assets/rock.obj:mesh0");
    const MeshAsset small = loadedMesh(level);
    REQUIRE(!small.indices.empty());
    CHECK(small.indices.size() < base.indices.size());

    saveAgain(rock, [&] { writeText(rock, sphereObj(3.0f)); });
    const MeshAsset large = loadedMesh(level);
    CHECK_NEAR(large.bounds.max.y, small.bounds.max.y * 3.0f, 1e-3f);
}

TEST("a level its file's settings ask for reads the lightmap of the part it is made from, as its own levels do, and another file's mesh its own") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/rock.obj", sphereObj(1.0f));
    writeText(root / "assets/rock.obj.import", R"({"lods": {"mesh0": [0.5], "mesh0:lod1": [0.5]}})");
    writeText(root / "assets/pebble.obj", sphereObj(0.5f));
    const std::string base  = "assets/rock.obj:mesh0";
    const std::string level = LOD::levelName(base, 1);
    for (const std::string& mesh : {base, std::string("assets/pebble.obj:mesh0")}) {
        REQUIRE(Cook::cookFile(AssetFolder::project(), AssetName::fileOf(mesh)));
        REQUIRE(unwrapped(mesh));
    }

    CHECK(loadedMesh(base).chartsOf == base);
    CHECK(loadedMesh(level).chartsOf == base);
    CHECK(loadedMesh(LOD::levelName(level, 1)).chartsOf == base);
    CHECK(loadedMesh("assets/pebble.obj:mesh0").chartsOf == "assets/pebble.obj:mesh0");
}

TEST("a level asked for after its mesh was unwrapped reads that mesh's lightmap too, and the unwrapped mesh is not made again") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/rock.obj", sphereObj(1.0f));
    const std::string base = "assets/rock.obj:mesh0";
    REQUIRE(Cook::cookFile(AssetFolder::project(), "assets/rock.obj"));
    REQUIRE(unwrapped(base));
    const fs::path charted = cookedOf(base, LIGHTMAP_USE);
    const auto marks = markFiles(root);

    writeText(root / "assets/rock.obj.import", R"({"lods": {"mesh0": [0.5], "mesh0:lod1": [0.5]}})");
    const std::string level = LOD::levelName(base, 1);
    // The first load of it cooks it.
    CHECK(loadedMesh(level).chartsOf == base);
    CHECK(loadedMesh(LOD::levelName(level, 1)).chartsOf == base);
    CHECK(loadedMesh(base).chartsOf == base);
    CHECK(cookedOf(base, LIGHTMAP_USE) == charted);
    CHECK(touched(marks).empty());
}

TEST("a cook from nothing of a ship writes its mesh, plain and unwrapped, and the level made from each byte for byte as the last did") {
    const fs::path ship     = testProjects() / "stress/assets/models/dutch_ship_medium";
    const std::string mesh  = "assets/ship/dutch_ship_medium_1k.gltf:mesh0";
    const std::string level = LOD::levelName(mesh, 1);

    std::vector<std::string> cooks;
    for (const char* project : {"once", "again"}) {
        const fs::path root = openCookingProject(project);
        fs::create_directories(root / "assets/ship");
        fs::copy(ship, root / "assets/ship", fs::copy_options::recursive);
        loadedMesh(mesh);
        REQUIRE(unwrapped(mesh));
        std::string& bytes = cooks.emplace_back();
        for (const std::string& name : {mesh, level}) {
            for (const char* use : {"", LIGHTMAP_USE}) bytes += readText(cookedOf(name, use));
        }
    }
    REQUIRE(!cooks[0].empty());
    CHECK(cooks[0] == cooks[1]);
}

TEST("a cooked file damaged on disk is refused at load, deleted, and cooked again by the next load") {
    CookedProject project;
    // Spoil the bodies and keep the length, so the header passes.
    for (const auto& [type, name] : {std::pair{AssetType::AudioClip, std::string("assets/chime.wav")},
                                     std::pair{AssetType::Mesh, std::string("assets/box.obj:mesh0")}}) {
        const fs::path path = cookedOf(name);
        std::string bytes   = readText(path);
        for (size_t i = 20; i < bytes.size(); ++i) bytes[i] = '\xff';
        writeText(path, bytes);
        REQUIRE(AssetCook::isCookedCurrent(type, path));
    }
    const fs::path sound = cookedOf("assets/chime.wav");
    const fs::path mesh  = cookedOf("assets/box.obj:mesh0");

    // A sound is read at once, so the load of a refused one fails. A refused mesh stays an empty one.
    ResourceManager loaded;
    CHECK(!loadAsset(AssetType::AudioClip, "assets/chime.wav", loaded));
    CHECK(loadAsset(AssetType::Mesh, "assets/box.obj:mesh0", loaded));
    CHECK(!awaitAsyncLoads(loaded));
    CHECK(loaded.get(loaded.findByName<MeshAsset>("assets/box.obj:mesh0")).vertices.empty());
    CHECK(countInLog("could not be read") == 2);
    std::error_code ec;
    CHECK(!fs::exists(sound, ec));
    CHECK(!fs::exists(mesh, ec));

    ResourceManager again;
    CHECK(loadAsset(AssetType::AudioClip, "assets/chime.wav", again));
    CHECK(loadAsset(AssetType::Mesh, "assets/box.obj:mesh0", again));
    REQUIRE(awaitAsyncLoads(again));
    CHECK(again.get(again.findByName<AudioClipAsset>("assets/chime.wav")).samples() == chimeSamples());
    CHECK(again.get(again.findByName<MeshAsset>("assets/box.obj:mesh0")).indices.size() == 36);
}

TEST("a part its file no longer has, a file not there and a mesh made in code load nothing, saying so, and cost no other") {
    const fs::path root = openCookingProject();
    const fs::path pair = root / "assets/pair.gltf";
    writeText(pair, boxesGltf(2));
    CHECK(loadedMesh("assets/pair.gltf:mesh1").indices.size() == 36u);

    // The second mesh is gone from the file, but it still has a row and a cooked file.
    saveAgain(pair, [&] { writeText(pair, boxesGltf(1)); });
    CHECK(loadedMesh("assets/pair.gltf:mesh0").indices.size() == 36u);
    ResourceManager resources;
    const MeshHandle gone = loadAsset<MeshAsset>("assets/pair.gltf:mesh1", resources);
    REQUIRE(gone);
    CHECK(!awaitAsyncLoads(resources));
    CHECK(resources.get(gone).vertices.empty());
    CHECK(countInLog("mesh 'assets/pair.gltf:mesh1' was not made from its file") == 1);
    CHECK(!AssetFolder::project().find("assets/pair.gltf:mesh1", ""));
    CHECK(AssetFolder::project().find("assets/pair.gltf:mesh0", ""));

    CHECK(!loadTexture("assets/gone.png", {}, resources));
    CHECK(countInLog("its file assets/gone.png is not there") == 1);
    const std::string made = "test:made";
    resources.add(engineShape(EngineShapes::CUBE), made);
    ResourceManager fresh;
    CHECK(!loadAsset<MeshAsset>(made, fresh));
    CHECK(countInLog("mesh '" + made + "': it names no mesh file") == 1);
    CHECK(!AssetFolder::project().contains(made));
}

TEST("a part its file does not have is cooked for once, however often it is asked for and whatever else is") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/pair.gltf", boxesGltf(2));
    AssetFolder& folder = AssetFolder::project();
    for (int round = 0; round < 3; ++round) {
        for (const char* part : {":mesh0", ":mesh7", ":mesh8"}) {
            const std::string name = std::string("assets/pair.gltf") + part;
            CHECK(Cook::cookAsset(folder, AssetType::Mesh, name, {}) == (name.back() == '0'));
        }
        CHECK(Cook::cookFile(folder, "assets/pair.gltf"));
    }
    for (const char* part : {"7", "8"}) {
        CHECK(countInLog(std::string("mesh 'assets/pair.gltf:mesh") + part + "' was not made from its file") == 1);
    }
}

TEST("a level that cannot be coarser is as fine as the mesh it is made from, and is there for a scene that names it") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    writeText(root / "assets/box.obj.import", R"({"lods": {"mesh0": [0.5]}})");
    const MeshAsset base  = loadedMesh("assets/box.obj:mesh0");
    const MeshAsset level = loadedMesh(LOD::levelName("assets/box.obj:mesh0", 1));
    CHECK(level.indices == base.indices);
    CHECK(countInLog("the decimation took nothing away") == 1);
}

namespace {

// The hash of what COOKER_VERSION bakes from the inputs below, the same on every platform. When it changes, bump COOKER_VERSION and pin the pair the test prints.
constexpr uint32_t PINNED_COOKER_VERSION = 31;
constexpr uint64_t PINNED_COOKER_OUTPUT  = 0x8b72585f3dc2f1aeull;

struct Hash {
    uint64_t value = FNV1A_OFFSET_BASIS;
    void add(const std::string& bytes) { value = fnv1a64Bytes(bytes.data(), bytes.size(), value); }
};

TextureAsset texture(TextureParams params) {
    TextureAsset out;
    params.width     = 4;
    params.height    = 4;
    params.mipLevels = 1;
    out.params       = params;
    out.pixelData.resize(static_cast<size_t>(textureLevelBytes(params, 0)));
    for (size_t i = 0; i < out.pixelData.size(); ++i) out.pixelData[i] = static_cast<uint8_t>(i * 31);
    return out;
}

std::string pinnedGlb() {
    const std::vector<uint8_t> pixels = {255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 255, 40, 80, 120, 0};
    const std::string png = pngBytes(2, 2, 4, pixels);
    Gltf gltf;
    const int view  = gltf.view(png.data(), png.size());
    const int image = gltf.add("images", {{"bufferView", view}, {"mimeType", "image/png"}});
    gltf.add("textures", {{"source", image}});
    const int material = gltf.add("materials", {
        {"name", "pinned"},
        {"alphaMode", "MASK"},
        {"alphaCutoff", 0.4},
        {"emissiveFactor", {0.5, 0.25, 0.0}},
        {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}},
                                  {"baseColorFactor", {1.0, 0.5, 0.25, 1.0}},
                                  {"metallicFactor", 0.3},
                                  {"roughnessFactor", 0.6}}},
    });
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 2.0f, 3.0f}), material)}});
    gltf.add("scenes", {{"nodes", {0}}});
    return gltf.binary();
}

} // namespace

TEST("a cook asked to stop, by Ctrl+C or SIGTERM, cooks no world and no file after it") {
    const fs::path root = openCookingProject();
    writeText(root / "assets/box.obj", objText(boxFaces({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f})));
    const Scene           world;
    const ResourceManager resources;
    REQUIRE(SceneSerializer::save(world, resources, (root / Roots::Folder::scenes / "main.json").string()));
    Vkm::Platform::listenForStop();
    std::raise(SIGTERM);
    REQUIRE(Vkm::Platform::stopRequested());

    CHECK(!Cook::cookGame(Project{}));
    CHECK(!Cook::cookFolder(AssetFolder::project()));
    CHECK(!AssetFolder::project().find("assets/box.obj:mesh0", ""));
}

TEST("what the cooker writes of every kind is pinned to its version") {
    const fs::path root = openProject();
    Hash hash;

    // One texture for each enumerator a cooked texture holds, so a renumbered one changes its byte.
    std::vector<TextureParams> every;
    using F = TextureInternalFormat;
    const F formats[] = {
        F::R8, F::RG8, F::RGB8, F::RGBA8, F::SRGB8, F::SRGBA8, F::R16F, F::RG16F, F::RGBA16F,
        F::BC4R, F::BC5RG, F::BC7RGBA, F::BC7SRGBA,
    };
    for (const F format : formats) {
        TextureParams p;
        p.internalFormat = format;
        every.push_back(p);
    }
    const TextureWrapMode wraps[] = {
        TextureWrapMode::Repeat,
        TextureWrapMode::MirroredRepeat,
        TextureWrapMode::ClampToEdge,
        TextureWrapMode::ClampToBorder,
    };
    for (const TextureWrapMode wrap : wraps) {
        TextureParams p;
        p.wrapS = wrap;
        p.wrapT = wrap;
        every.push_back(p);
    }
    for (const TextureFilterOverride filter : {TextureFilterOverride::None, TextureFilterOverride::Nearest}) {
        TextureParams p;
        p.filterOverride = filter;
        every.push_back(p);
    }
    const fs::path cooked = scratch() / "pin.vkmc";
    for (const TextureParams& params : every) {
        REQUIRE(AssetCook::writeTexture(cooked, texture(params)));
        hash.add(readText(cooked));
    }

    const std::vector<F> sources = {F::SRGBA8, F::RGB8, F::R8, F::RG8, F::R16F, F::RGBA16F};
    for (const F format : sources) {
        TextureAsset source;
        source.params.width          = 16;
        source.params.height         = 8;
        source.params.internalFormat = format;
        const size_t values = 16 * 8 * channelsOf(format);
        for (size_t i = 0; i < values; ++i) {
            const auto value = static_cast<uint8_t>((i * i * 7 + i * 13) & 0xFF);
            if (!isHalfFloatFormat(format)) {
                source.pixelData.push_back(value);
                continue;
            }
            // Real half floats, because many random byte pairs are not numbers when read as halves.
            const uint16_t half = glm::packHalf1x16(static_cast<float>(value) / 16.0f);
            const auto* bytes   = reinterpret_cast<const uint8_t*>(&half);
            source.pixelData.insert(source.pixelData.end(), bytes, bytes + sizeof(half));
        }
        TextureAsset baked;
        REQUIRE(Cook::bakeTexture(source, baked, format == F::RGB8 ? &source : nullptr));
        REQUIRE(AssetCook::writeTexture(cooked, baked));
        hash.add(readText(cooked));
        if (format != F::SRGBA8) continue;
        source.alpha = TextureAlpha::CutOut;
        REQUIRE(Cook::bakeTexture(source, baked));
        REQUIRE(AssetCook::writeTexture(cooked, baked));
        hash.add(readText(cooked));
    }
    MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    sphere.material = "pin.gltf:mat0";
    unwrapLightmap(sphere, "pin");
    optimizeMeshForGpu(sphere);
    REQUIRE(AssetCook::writeMesh(cooked, sphere));
    hash.add(readText(cooked));
    const MeshAsset level = decimateMesh(engineShape(EngineShapes::SPHERE), 0.3f).mesh;
    REQUIRE(AssetCook::writeMesh(cooked, level));
    hash.add(readText(cooked));

    writeText(root / "rig.gltf", riggedGltf());
    writeText(root / "box.obj", objText(boxFaces({0, 0, 0}, {1, 2, 3})));
    writeText(root / "pin.glb", pinnedGlb());
    for (const char* file : {"rig.gltf", "box.obj", "pin.glb"}) {
        const auto model = loadSourceModel((root / file).string(), file);
        REQUIRE(model);
        for (const SourceMesh& mesh : model->meshes) {
            REQUIRE(AssetCook::writeMesh(cooked, mesh.geometry));
            hash.add(readText(cooked));
        }
    }
    const auto pin = loadSourceModel((root / "pin.glb").string(), "pin.glb");
    REQUIRE(pin);
    REQUIRE(AssetCook::writeMaterial(cooked, materialDocument(*pin, "pin.glb", 0).dump()));
    hash.add(readText(cooked));

    const auto rigModel = loadSourceModel((root / "rig.gltf").string(), "rig.gltf");
    REQUIRE(rigModel);
    const Rig rig = buildRig(*rigModel, "rig.gltf");
    const ClipRig bound{rig.skeleton, "rig.gltf:skeleton"};
    const AnimationClipAsset clip = buildClip(*rigModel, "rig.gltf", 0, bound, {{"step", 0.5f}});
    REQUIRE(AssetCook::writeSkeleton(cooked, rig.skeleton));
    hash.add(readText(cooked));
    REQUIRE(AssetCook::writeAnimationClip(cooked, clip));
    hash.add(readText(cooked));
    AudioClipAsset sound;
    REQUIRE(Clip::make(22050, 2, chimeSamples(), sound) == "");
    REQUIRE(AssetCook::writeAudioClip(cooked, sound));
    hash.add(readText(cooked));
    FontAsset font;
    std::string why;
    REQUIRE(Cook::bakeFont(engineFont(), font, why));
    REQUIRE(AssetCook::writeFont(cooked, font));
    hash.add(readText(cooked));

    ResourceManager resources;
    TerrainAsset ground;
    ground.resolution = TerrainAsset::MIN_RESOLUTION;
    ground.size       = 20.0f;
    ground.heights.assign(ground.resolution * ground.resolution, 0.0f);
    ground.weights.assign(ground.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t i = 0; i < ground.heights.size(); ++i) ground.heights[i] = 0.01f * static_cast<float>(i % 97);
    REQUIRE(AssetCook::writeTerrain(cooked, TerrainFile::encode(ground, resources)));
    hash.add(readText(cooked));

    std::printf(
        "  COOKER_VERSION %u bakes %016llx\n",
        AssetCook::COOKER_VERSION,
        static_cast<unsigned long long>(hash.value)
    );
    REQUIRE(AssetCook::COOKER_VERSION == PINNED_COOKER_VERSION);
    CHECK(hash.value == PINNED_COOKER_OUTPUT);
}
