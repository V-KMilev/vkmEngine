// Model files, imported as the editor imports them.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include <glm/gtc/type_precision.hpp>
#include <nlohmann/json.hpp>

#include "cook/cook.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "import/model/model_import.h"
#include "import/model/source_model.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "mesh/mesh_decimate.h"
#include "resource/asset/mesh_asset.h"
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
namespace fs = std::filesystem;

namespace {

// The box's sides differ, so a wrong up axis or a wrong unit shows in its bounds.
const glm::vec3 LOW(-0.5f, 0.0f, -0.25f);
const glm::vec3 HIGH(0.5f, 2.0f, 0.25f);

using Corner = std::tuple<long, long, long, long, long, long, long, long>;
std::vector<Corner> cornersOf(const MeshAsset& mesh) {
    const auto r = [](float v) { return std::lround(v * 1000.0f); };
    std::vector<Corner> corners;
    for (const uint32_t index : mesh.indices) {
        const Vertex& v = mesh.vertices[index];
        corners.emplace_back(
            r(v.position.x),
            r(v.position.y),
            r(v.position.z),
            r(v.normal.x),
            r(v.normal.y),
            r(v.normal.z),
            r(v.uv.x),
            r(v.uv.y)
        );
    }
    std::sort(corners.begin(), corners.end());
    return corners;
}

std::vector<Corner> cornersOf(const std::vector<Face>& faces) {
    MeshAsset mesh;
    for (const Face& face : faces) {
        for (const int k : {0, 1, 2, 0, 2, 3}) {
            mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back({face.corners[k], face.normal, face.uvs[k], glm::vec4(0.0f)});
        }
    }
    return cornersOf(mesh);
}

float volumeOf(const MeshAsset& mesh) {
    double volume = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3& a = mesh.vertices[mesh.indices[i]].position;
        const glm::vec3& b = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c = mesh.vertices[mesh.indices[i + 2]].position;
        volume += glm::dot(a, glm::cross(b, c));
    }
    return static_cast<float>(volume / 6.0);
}

EntityId drawing(Scene& scene, MeshHandle mesh) {
    EntityId found{};
    scene.forEach<Mesh>([&](EntityId id, const Mesh& drawn) {
        if (drawn.mesh == mesh) found = id;
    });
    return found;
}

EntityId parentOf(const Scene& scene, EntityId id) {
    return scene.has<Hierarchy>(id) ? scene.get<Hierarchy>(id).parent() : EntityId{};
}

MeshHandle importBox(const std::string& ref, ResourceManager& resources, Scene& scene) {
    const ModelImport result = importModelIntoScene(ref, resources, scene);
    REQUIRE(result.ok);
    REQUIRE(awaitAsyncLoads(resources));
    const MeshHandle mesh = resources.findByName<MeshAsset>(ref + ":mesh0");
    REQUIRE(mesh);
    return mesh;
}

} // namespace

TEST("a glTF imports as its mesh in meters on the engine's axes, its V turned up and its parts named by the file") {
    const auto root = openCookingProject();
    Gltf gltf;
    const int mesh = addMesh(gltf, boxFaces(LOW, HIGH));
    gltf.add("nodes", {{"name", "stand"}, {"children", {1}}});
    gltf.add("nodes", {{"name", "box"}, {"mesh", mesh}, {"translation", {0.0, 0.0, 3.0}}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/box.gltf", gltf.text());

    ResourceManager resources;
    Scene scene;
    const MeshHandle box = importBox("assets/box.gltf", resources, scene);
    const MeshAsset& m   = resources.get(box);
    CHECK(m.vertices.size() == 24);
    CHECK(m.indices.size() == 36);
    CHECK_NEAR(m.bounds.min, LOW, 1e-5f);
    CHECK_NEAR(m.bounds.max, HIGH, 1e-5f);
    CHECK_NEAR(volumeOf(m), 1.0f, 1e-4f);
    CHECK(cornersOf(m) == cornersOf(boxFaces(LOW, HIGH)));
    // The file has no tangents, so each vertex gets one along +U.
    for (const Vertex& v : m.vertices) {
        CHECK_NEAR(glm::dot(glm::vec3(v.tangent), v.normal), 0.0f, 1e-4f);
        CHECK_NEAR(glm::length(glm::vec3(v.tangent)), 1.0f, 1e-4f);
        if (v.normal.z > 0.5f) CHECK_NEAR(glm::vec3(v.tangent), glm::vec3(1.0f, 0.0f, 0.0f), 1e-4f);
    }

    const EntityId placed = drawing(scene, box);
    REQUIRE(placed);
    CHECK_NEAR(scene.get<Transform>(placed).position, glm::vec3(0.0f, 0.0f, 3.0f), 1e-6f);
    CHECK(resources.isAlive(scene.get<Mesh>(placed).material));

    const size_t meshes    = resources.countOfType<MeshAsset>();
    const size_t materials = resources.countOfType<MaterialAsset>();
    Scene again;
    CHECK(importBox("assets/box.gltf", resources, again) == box);
    CHECK(resources.countOfType<MeshAsset>() == meshes);
    CHECK(resources.countOfType<MaterialAsset>() == materials);
    CHECK(scene.get<Mesh>(placed).material == again.get<Mesh>(drawing(again, box)).material);
}

TEST("a GLB's embedded image imports as its material's texture") {
    const auto root = openCookingProject();
    const std::vector<uint8_t> pixels = {255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 255, 40, 80, 120, 0};
    const std::string png = pngBytes(2, 2, 4, pixels);

    Gltf gltf;
    const int view  = gltf.view(png.data(), png.size());
    const int image = gltf.add("images", {{"bufferView", view}, {"mimeType", "image/png"}});
    gltf.add("textures", {{"source", image}});
    const int material = gltf.add("materials", {
        {"name", "painted"},
        {"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}},
                                  {"baseColorFactor", {1.0, 0.5, 0.25, 1.0}},
                                  {"metallicFactor", 0.0},
                                  {"roughnessFactor", 0.6}}},
    });
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(LOW, HIGH), material)}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/painted.glb", gltf.binary());

    ResourceManager resources;
    Scene scene;
    const MeshHandle box = importBox("assets/painted.glb", resources, scene);
    const MaterialHandle painted = scene.get<Mesh>(drawing(scene, box)).material;
    REQUIRE(painted);
    const MaterialAsset& m = resources.get(painted);
    CHECK(m.name() == "assets/painted.glb:mat0");
    CHECK_NEAR(m.albedo, glm::vec4(1.0f, 0.5f, 0.25f, 1.0f), 1e-6f);
    CHECK_NEAR(m.roughness, 0.6f, 1e-6f);
    REQUIRE(resources.isAlive(m.albedoTexture));
    const TextureAsset& texture = resources.get(m.albedoTexture);
    CHECK(texture.name() == "assets/painted.glb:img0");
    CHECK(texture.isSrgb());
    CHECK(texture.params.width == 2);
    CHECK(texture.params.height == 2);
    // Too small to compress, and stored from the bottom row up, as every texture is.
    const std::vector<uint8_t> bottomUp = {0, 0, 255, 255, 40, 80, 120, 0, 255, 0, 0, 255, 0, 255, 0, 128};
    REQUIRE(texture.pixelData.size() >= bottomUp.size());
    CHECK(std::vector<uint8_t>(texture.pixelData.begin(), texture.pixelData.begin() + 16) == bottomUp);

    // Loaded by its name alone, the image is read from the model file again.
    ResourceManager other;
    const TextureHandle again = loadTexture("assets/painted.glb:img0", {}, other);
    REQUIRE(again);
    REQUIRE(awaitAsyncLoads(other));
    CHECK(other.get(again).pixelData == texture.pixelData);
}

TEST("an OBJ in meters and an FBX in centimeters with Z up import the box the glTF does") {
    const auto root = openCookingProject();
    const std::vector<Face> faces = boxFaces(LOW, HIGH);
    writeText(root / "assets/box.obj", objText(faces));
    writeText(root / "assets/box.fbx", fbxText(faces));

    for (const char* ref : {"assets/box.obj", "assets/box.fbx"}) {
        std::printf("  %s\n", ref);
        ResourceManager resources;
        Scene scene;
        const MeshHandle box = importBox(ref, resources, scene);
        CHECK(resources.get(box).vertices.size() == 24);

        // The importer may put a turn of the axes on a node, but never a change of unit.
        MeshAsset world = resources.get(box);
        for (EntityId at = drawing(scene, box); at; at = parentOf(scene, at)) {
            const Transform& pose = scene.get<Transform>(at);
            CHECK_NEAR(pose.scale, glm::vec3(1.0f), 1e-5f);
            for (Vertex& v : world.vertices) {
                v.position = pose.position + pose.rotation * (pose.scale * v.position);
                v.normal   = pose.rotation * v.normal;
            }
        }
        world.computeAndSetBounds();
        CHECK_NEAR(world.bounds.min, LOW, 1e-4f);
        CHECK_NEAR(world.bounds.max, HIGH, 1e-4f);
        CHECK_NEAR(volumeOf(world), 1.0f, 1e-3f);
        CHECK(cornersOf(world) == cornersOf(faces));
    }
}

TEST("a vertex that a model gives no normal gets its face's") {
    const auto root = openCookingProject();
    std::vector<Face> whole   = boxFaces(LOW, HIGH);
    std::vector<Face> lacking = whole;
    lacking[0].normal = glm::vec3(0.0f);
    // A face of one point faces nowhere, so it gets +Y.
    whole.push_back({{}, glm::vec3(0.0f, 1.0f, 0.0f), {}});
    lacking.push_back({});

    Gltf some;
    some.add("nodes", {{"mesh", addMesh(some, lacking)}});
    some.add("scenes", {{"nodes", {0}}});
    Gltf none = some;
    none.doc["meshes"][0]["primitives"][0]["attributes"].erase("NORMAL");
    writeText(root / "assets/some.gltf", some.text());
    writeText(root / "assets/none.gltf", none.text());
    writeText(root / "assets/some.obj", objText(lacking));

    for (const char* ref : {"assets/some.gltf", "assets/none.gltf", "assets/some.obj"}) {
        std::printf("  %s\n", ref);
        ResourceManager resources;
        Scene scene;
        CHECK(cornersOf(resources.get(importBox(ref, resources, scene))) == cornersOf(whole));
    }
}

TEST("a vertex whose normal lies along its texture's U gets a tangent across that normal") {
    const auto root = openCookingProject();
    std::vector<Face> faces = boxFaces(LOW, HIGH);
    faces[0].normal = glm::normalize(faces[0].corners[1] - faces[0].corners[0]);
    Gltf gltf;
    gltf.add("nodes", {{"mesh", addMesh(gltf, faces)}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/box.gltf", gltf.text());
    writeText(root / "assets/box.obj", objText(faces));

    for (const char* ref : {"assets/box.gltf", "assets/box.obj"}) {
        std::printf("  %s\n", ref);
        ResourceManager resources;
        Scene scene;
        for (const Vertex& v : resources.get(importBox(ref, resources, scene)).vertices) {
            CHECK_NEAR(glm::length(glm::vec3(v.tangent)), 1.0f, 1e-4f);
            CHECK_NEAR(glm::dot(glm::vec3(v.tangent), v.normal), 0.0f, 1e-4f);
        }
    }
}

TEST("a model's metallic-roughness map is read paired with its normal map, and its normal map alone") {
    const auto root = openCookingProject();
    writeImage(root / "assets/maps/bumps.png", 4, 4, 3, std::vector<uint8_t>(48, 128));
    writeImage(root / "assets/maps/rough.png", 4, 4, 3, std::vector<uint8_t>(48, 90));
    Gltf gltf;
    for (const char* file : {"maps/bumps.png", "maps/rough.png"}) {
        gltf.add("textures", {{"source", gltf.add("images", {{"uri", file}})}});
    }
    const int material = gltf.add("materials", {
        {"normalTexture", {{"index", 0}}},
        {"pbrMetallicRoughness", {{"metallicRoughnessTexture", {{"index", 1}}}}},
    });
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(LOW, HIGH), material)}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/kit.gltf", gltf.text());

    ResourceManager resources;
    Scene scene;
    const MeshHandle box   = importBox("assets/kit.gltf", resources, scene);
    const MaterialAsset& m = resources.get(scene.get<Mesh>(drawing(scene, box)).material);
    REQUIRE(resources.isAlive(m.metallicRoughnessTexture));
    REQUIRE(resources.isAlive(m.normalTexture));
    const TextureAsset& rough = resources.get(m.metallicRoughnessTexture);
    CHECK(rough.name() == "assets/maps/rough.png");
    CHECK(rough.use().spelled() == "Data+assets/maps/bumps.png");
    CHECK(resources.get(m.normalTexture).use().spelled() == "Normal");

    const std::optional<TableRow> row =
        AssetFolder::project().find("assets/maps/rough.png", rough.use().spelled());
    REQUIRE(row);
    CHECK(std::count(row->inputs.begin(), row->inputs.end(), "assets/maps/bumps.png") == 1);
}

TEST("a model names the files beside it as its parse finds them, and its pictures when asked") {
    const auto root = openProject();
    const fs::path kit = root / "assets/kit";
    const std::vector<Face> faces = boxFaces(LOW, HIGH);
    for (const char* picture : {"maps/a b.png", "maps/stone.png", "maps/crate.png"}) {
        writeImage(kit / picture, 2, 2, 3, std::vector<uint8_t>(12, 60));
    }
    // The URIs are percent-encoded.
    Gltf gltf;
    gltf.add("images", {{"uri", "maps/a%20b.png"}});
    gltf.add("nodes", {{"mesh", addMesh(gltf, faces)}});
    gltf.add("scenes", {{"nodes", {0}}});
    nlohmann::json doc = gltf.doc;
    doc["buffers"] = {{{"byteLength", gltf.bin.size()}, {"uri", "box%20data.bin"}}};
    writeText(kit / "box.gltf", doc.dump());
    writeText(kit / "box data.bin", gltf.bin);
    // One .glb with its buffer in a file beside it, and one with the buffer inside.
    writeText(kit / "split.glb", gltf.binary("box%20data.bin"));
    writeText(kit / "whole.glb", gltf.binary());
    writeText(kit / "tile.obj", "mtllib tile.mtl\n" + objText(faces));
    writeText(kit / "tile.mtl", "newmtl stone\nmap_Kd maps/stone.png\n");
    writeText(kit / "crate.fbx", fbxText(faces, 0, "maps/crate.png"));

    using Files = std::vector<fs::path>;
    const auto named = [&](const char* model, ModelFiles which) { return filesNamedBy(kit / model, which); };
    CHECK(named("box.gltf", ModelFiles::Read) == Files{kit / "box.gltf", kit / "box data.bin"});
    CHECK(named("box.gltf", ModelFiles::AndImages) == Files{
        kit / "box.gltf",
        kit / "box data.bin",
        kit / "maps/a b.png"
    });
    CHECK(named("split.glb", ModelFiles::Read) == Files{kit / "split.glb", kit / "box data.bin"});
    CHECK(named("split.glb", ModelFiles::AndImages) == Files{
        kit / "split.glb",
        kit / "box data.bin",
        kit / "maps/a b.png"
    });
    CHECK(named("whole.glb", ModelFiles::Read) == Files{kit / "whole.glb"});
    CHECK(named("tile.obj", ModelFiles::Read) == Files{kit / "tile.obj", kit / "tile.mtl"});
    CHECK(named("tile.obj", ModelFiles::AndImages) == Files{
        kit / "tile.obj",
        kit / "tile.mtl",
        kit / "maps/stone.png"
    });
    CHECK(named("crate.fbx", ModelFiles::Read) == Files{kit / "crate.fbx"});
    CHECK(named("crate.fbx", ModelFiles::AndImages) == Files{kit / "crate.fbx", kit / "maps/crate.png"});

    // With no material library named, the .mtl of the same name is listed once it exists.
    writeText(kit / "plain.obj", objText(faces));
    CHECK(named("plain.obj", ModelFiles::Read) == Files{kit / "plain.obj"});
    writeText(kit / "plain.mtl", "newmtl stone\n");
    CHECK(named("plain.obj", ModelFiles::Read) == Files{kit / "plain.obj", kit / "plain.mtl"});
}

TEST("a model whose buffer is a file of its own follows that file saved again, in either glTF container") {
    const fs::path assets = openCookingProject() / "assets";
    const auto boxOf = [](const glm::vec3& high) {
        Gltf gltf;
        gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(glm::vec3(0.0f), high))}});
        gltf.add("scenes", {{"nodes", {0}}});
        return gltf;
    };
    const Gltf low = boxOf({1.0f, 1.0f, 1.0f});
    nlohmann::json text = low.doc;
    text["buffers"] = {{{"byteLength", low.bin.size()}, {"uri", "box.bin"}}};
    writeText(assets / "box.gltf", text.dump());
    writeText(assets / "box.glb", low.binary("box.bin"));
    writeText(assets / "box.bin", low.bin);
    const auto height = [](const char* name) {
        ResourceManager resources;
        const MeshHandle mesh = loadAsset<MeshAsset>(name, resources);
        REQUIRE(mesh);
        REQUIRE(awaitAsyncLoads(resources));
        float top = 0.0f;
        for (const Vertex& v : resources.get(mesh).vertices) top = std::max(top, v.position.y);
        return top;
    };
    CHECK_NEAR(height("assets/box.gltf:mesh0"), 1.0f, 1e-3f);
    CHECK_NEAR(height("assets/box.glb:mesh0"), 1.0f, 1e-3f);

    saveAgain(assets / "box.bin", [&] { writeText(assets / "box.bin", boxOf({1.0f, 3.0f, 1.0f}).bin); });
    CHECK_NEAR(height("assets/box.gltf:mesh0"), 3.0f, 1e-3f);
    CHECK_NEAR(height("assets/box.glb:mesh0"), 3.0f, 1e-3f);
}

TEST("a skinned glTF imports its rig, its clip and a mesh bound to them") {
    const auto root = openCookingProject();
    writeText(root / "assets/rig.gltf", riggedGltf());
    const float half = std::sqrt(0.5f);

    ResourceManager resources;
    Scene scene;
    const MeshHandle body = importBox("assets/rig.gltf", resources, scene);

    const SkeletonHandle rig = resources.findByName<SkeletonAsset>("assets/rig.gltf:skeleton");
    REQUIRE(rig);
    const SkeletonAsset& s = resources.get(rig);
    REQUIRE(s.bones.size() == 2);
    CHECK(s.bones[0].name == "hip");
    CHECK(s.bones[0].parent == -1);
    CHECK(s.bones[1].name == "spine");
    CHECK(s.bones[1].parent == 0);
    CHECK(findSkeletonFault(s).empty());
    CHECK_NEAR(s.inverseBind[1][3], glm::vec4(0.0f, -1.0f, 0.0f, 1.0f), 1e-6f);
    CHECK_NEAR(s.bindPose[1].position, glm::vec3(0.0f, 1.0f, 0.0f), 1e-6f);

    const AnimationClipHandle sway = resources.findByName<AnimationClipAsset>("assets/rig.gltf:clip0");
    REQUIRE(sway);
    const AnimationClipAsset& c = resources.get(sway);
    CHECK(findClipFault(c).empty());
    CHECK(c.skeleton == s.name());
    CHECK_NEAR(c.duration, 1.0f, 1e-6f);
    REQUIRE(c.bones.size() == 2);
    REQUIRE(c.bones[1].rotation.count == 2);
    CHECK_NEAR(c.rotationTimes[c.bones[1].rotation.first + 1], 1.0f, 1e-6f);
    const glm::quat quarterTurn(half, 0.0f, 0.0f, half);
    CHECK_NEAR(nearerSign(c.rotations[c.bones[1].rotation.first + 1], quarterTurn), quarterTurn, 1e-5f);
    REQUIRE(c.bones[0].position.count == 3);
    CHECK_NEAR(c.positions[c.bones[0].position.first + 1], glm::vec3(0.0f, 0.5f, 0.0f), 1e-6f);
    CHECK(c.bones[0].rotation.count == 0);

    const MeshAsset& m = resources.get(body);
    CHECK(m.skeleton == s.name());
    REQUIRE(m.skin.size() == m.vertices.size());
    CHECK(findMeshFault(m).empty());
    for (size_t i = 0; i < m.skin.size(); ++i) {
        const SkinVertex& skin = m.skin[i];
        CHECK(skin.weights[0] + skin.weights[1] + skin.weights[2] + skin.weights[3] == 255);
        if (m.vertices[i].position.y > 1.0f) {
            CHECK(skin.bones[0] == 1);
            CHECK(skin.weights[0] == 191);
            CHECK(skin.bones[1] == 0);
        } else {
            CHECK(skin.bones[0] == 0);
            CHECK(skin.weights[0] == 255);
        }
    }
    // The farthest a vertex is from a bone that moves it: a top corner from the hip.
    CHECK_NEAR(m.skinRadius, glm::length(glm::vec3(0.25f, 2.0f, 0.25f)), 1e-4f);

    int animators = 0;
    scene.forEach<Animator>([&](EntityId, const Animator& animator) {
        ++animators;
        CHECK(animator.skeleton == rig);
    });
    CHECK(animators == 1);
}

TEST("influences tied in weight, over two sets, put the lower bone first on every platform") {
    const auto root = openCookingProject();
    Gltf gltf;
    const std::vector<Face> faces = boxFaces(LOW, HIGH);
    const size_t corners = faces.size() * 4;
    // Every influence has the same weight, so only the rule for a tie decides which bones lead.
    const std::vector<glm::u8vec4> spineFirst(corners, glm::u8vec4(1, 0, 0, 0));
    const std::vector<glm::u8vec4> hipFirst(corners, glm::u8vec4(0, 1, 0, 0));
    const std::vector<glm::vec4>   quarters(corners, glm::vec4(0.25f, 0.25f, 0.0f, 0.0f));
    const int mesh = addMesh(gltf, faces);
    nlohmann::json& attributes = gltf.doc["meshes"][mesh]["primitives"][0]["attributes"];
    attributes["JOINTS_0"]     = gltf.joints(spineFirst);
    attributes["WEIGHTS_0"]    = gltf.vec4s(quarters);
    attributes["JOINTS_1"]     = gltf.joints(hipFirst);
    attributes["WEIGHTS_1"]    = gltf.vec4s(quarters);
    gltf.add("nodes", {{"name", "root"}, {"children", {1, 3}}});
    gltf.add("nodes", {{"name", "hip"}, {"children", {2}}});
    gltf.add("nodes", {{"name", "spine"}, {"translation", {0.0, 1.0, 0.0}}});
    gltf.add("nodes", {{"name", "body"}, {"mesh", mesh}, {"skin", 0}});
    gltf.add("skins", {{"joints", {1, 2}}});
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/tied.gltf", gltf.text());

    ResourceManager resources;
    Scene scene;
    const MeshAsset& m = resources.get(importBox("assets/tied.gltf", resources, scene));
    REQUIRE(m.skin.size() == m.vertices.size());
    // Four quarters round to 64 each, one more than 255 in all. The first gives it back.
    const SkinVertex tied = {{0, 0, 1, 1}, {63, 64, 64, 64}};
    for (const SkinVertex& skin : m.skin) CHECK(std::memcmp(&skin, &tied, sizeof(SkinVertex)) == 0);
}

TEST("what a glTF gives no bytes for is the zeros it means: every vertex on the first joint, a clip's one key at its start") {
    const auto root = openCookingProject();
    nlohmann::json document = parseJson(riggedGltf());
    const int joints = document["meshes"][0]["primitives"][0]["attributes"]["JOINTS_0"].get<int>();
    document["accessors"][joints].erase("bufferView");
    const nlohmann::json keys = document["animations"][0]["samplers"][0];
    document["accessors"][keys["input"].get<int>()].erase("bufferView");
    for (const char* each : {"input", "output"}) document["accessors"][keys[each].get<int>()]["count"] = 1;
    writeText(root / "assets/still.gltf", document.dump());

    ResourceManager resources;
    Scene scene;
    const MeshAsset& m = resources.get(importBox("assets/still.gltf", resources, scene));
    REQUIRE(m.skin.size() == m.vertices.size());
    for (const SkinVertex& skin : m.skin) {
        for (int k = 0; k < 4; ++k) CHECK(skin.bones[k] == 0);
    }
    const AnimationClipHandle still = resources.findByName<AnimationClipAsset>("assets/still.gltf:clip0");
    REQUIRE(still);
    const AnimationClipAsset& c = resources.get(still);
    REQUIRE(c.bones.size() == 2);
    REQUIRE(c.bones[1].rotation.count == 1);
    CHECK(c.rotationTimes[c.bones[1].rotation.first] == 0.0f);
    CHECK(c.rotations[c.bones[1].rotation.first] == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
}

TEST("a damaged or missing model file is refused, naming it, and nothing of it is added") {
    const auto root = openCookingProject();
    Gltf gltf;
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(LOW, HIGH))}});
    gltf.add("scenes", {{"nodes", {0}}});
    const std::string glb = gltf.binary();
    writeText(root / "assets/cut.glb", glb.substr(0, glb.size() / 2));
    writeText(root / "assets/garbled.gltf", "{ \"asset\": { \"version\": \"2.0\" }, \"meshes\": [ {");
    Gltf past = gltf;
    past.doc["accessors"][0]["count"] = 100000;  // far more positions than the buffer holds
    writeText(root / "assets/past.gltf", past.text());
    const std::string binaryFbx = std::string("Kaydara FBX Binary  \0\x1a\0", 23);
    writeText(root / "assets/garbled.fbx", binaryFbx + std::string(64, '\x7f'));
    // Two joints with one inverse bind matrix. Reading the second would read past the accessor.
    nlohmann::json shortSkin = parseJson(riggedGltf());
    shortSkin["accessors"][shortSkin["skins"][0]["inverseBindMatrices"].get<int>()]["count"] = 1;
    writeText(root / "assets/short_skin.gltf", shortSkin.dump());
    const auto withoutBytes = [](nlohmann::json document, const nlohmann::json& accessor) {
        document["accessors"][accessor.get<int>()].erase("bufferView");
        return document.dump();
    };
    const nlohmann::json  rigged = parseJson(riggedGltf());
    const nlohmann::json& part   = rigged["meshes"][0]["primitives"][0];
    const nlohmann::json& keys   = rigged["animations"][0]["samplers"][0];
    writeText(root / "assets/no_positions.gltf", withoutBytes(rigged, part["attributes"]["POSITION"]));
    writeText(root / "assets/no_indices.gltf", withoutBytes(rigged, part["indices"]));
    writeText(root / "assets/no_times.gltf", withoutBytes(rigged, keys["input"]));
    // Counts whose size in bytes overflows to 0, and a view longer than its buffer. cgltf accepts both.
    constexpr uint64_t ROUND = uint64_t{1} << 62;
    Gltf wrapped = gltf;
    const int indices = wrapped.doc["meshes"][0]["primitives"][0]["indices"].get<int>();
    const int view    = wrapped.doc["accessors"][indices]["bufferView"].get<int>();
    wrapped.doc["accessors"][indices]["count"] = ROUND + 1;
    writeText(root / "assets/wrapped.gltf", wrapped.text());
    const auto sparse = [&](uint64_t count) {
        Gltf with = gltf;
        nlohmann::json few;
        few["count"]   = count;
        few["indices"] = {{"bufferView", view}, {"componentType", 5125}};
        few["values"]  = {{"bufferView", view}};
        with.add("accessors", {{"componentType", 5126}, {"type", "VEC3"}, {"count", 100}, {"sparse", few}});
        return with;
    };
    writeText(root / "assets/wrapped_sparse.gltf", sparse(ROUND).text());
    Gltf vast = sparse(uint64_t{1} << 36);
    vast.doc["bufferViews"][view]["byteLength"] = uint64_t{1} << 40;
    writeText(root / "assets/vast_view.gltf", vast.text());
    const char* const refs[] = {
        "assets/missing.gltf",
        "assets/cut.glb",
        "assets/garbled.gltf",
        "assets/past.gltf",
        "assets/garbled.fbx",
        "assets/short_skin.gltf",
        "assets/no_positions.gltf",
        "assets/no_indices.gltf",
        "assets/no_times.gltf",
        "assets/wrapped.gltf",
        "assets/wrapped_sparse.gltf",
        "assets/vast_view.gltf",
    };
    for (const char* ref : refs) {
        std::printf("  %s\n", ref);
        ResourceManager resources;
        Scene scene;
        const int said = countInLog(std::string("'") + ref + "'");
        CHECK(!importModelIntoScene(ref, resources, scene).ok);
        CHECK(countInLog(std::string("'") + ref + "'") > said);
        CHECK(resources.countOfType<MeshAsset>() == 0);
        CHECK(resources.countOfType<MaterialAsset>() == 0);
        CHECK(scene.entityCount() == 0);
        const bool asked = static_cast<bool>(loadAsset<MeshAsset>(AssetName::mesh(ref, 0), resources));
        CHECK((!asked || !awaitAsyncLoads(resources)));
        // Refused by a check, not by a failed allocation.
        CHECK(countInLog("ended in an exception") == 0);
    }
}

TEST("a file that a model names and that is not there is named in the log, whether the model loads without it or not") {
    const auto root = openCookingProject();
    writeText(root / "assets/crate.obj", "mtllib paint.mtl\n" + objText(boxFaces(LOW, HIGH)));
    nlohmann::json document = parseJson(riggedGltf());
    document["buffers"][0]["uri"] = "bot.bin";
    writeText(root / "assets/bot.gltf", document.dump());

    CHECK(Cook::cookFile(AssetFolder::project(), "assets/crate.obj"));
    CHECK(countInLog("Model 'assets/crate.obj' names a file that is not there") == 1);
    CHECK(countInLog("paint.mtl") > 0);
    CHECK(!Cook::cookFile(AssetFolder::project(), "assets/bot.gltf"));
    CHECK(countInLog("Model 'assets/bot.gltf' names a file that is not there") == 1);
    CHECK(countInLog("bot.bin") > 0);
}

TEST("what a model has and the engine does not read is said: colors of vertices, a second UV set, and sharp pixels that no settings give") {
    const auto root = openCookingProject();
    const std::string png = pngBytes(2, 2, 4, std::vector<uint8_t>(16, 90));
    Gltf gltf;
    gltf.add("images", {{"bufferView", gltf.view(png.data(), png.size())}, {"mimeType", "image/png"}});
    gltf.add("samplers", {{"magFilter", 9728}});
    gltf.add("textures", {{"source", 0}, {"sampler", 0}});
    nlohmann::json paint = {{"name", "paint"}};
    paint["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", 0}, {"texCoord", 1}};
    gltf.add("materials", paint);
    gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(LOW, HIGH), 0)}});
    gltf.add("scenes", {{"nodes", {0}}});
    nlohmann::json& attributes     = gltf.doc["meshes"][0]["primitives"][0]["attributes"];
    const nlohmann::json positions = attributes["POSITION"];
    attributes["COLOR_0"] = positions;
    writeText(root / "assets/crate.glb", gltf.binary());
    CHECK(Cook::cookFile(AssetFolder::project(), "assets/crate.glb"));
    CHECK(countInLog("assets/crate.glb: the colors of its vertices are not read") == 1);
    CHECK(countInLog("Model 'assets/crate.glb': paint has a map on a second UV set") == 1);
    CHECK(countInLog("Image 'assets/crate.glb:img0' is smoothed") == 1);

    // An image beside the model can have the settings.
    gltf.doc["images"][0] = {{"uri", "bricks.png"}};
    writeText(root / "assets/bricks.png", png);
    writeText(root / "assets/bricks.png.import", R"({"filter": "nearest"})");
    writeText(root / "assets/wall.gltf", gltf.text());
    CHECK(Cook::cookFile(AssetFolder::project(), "assets/wall.gltf"));
    CHECK(countInLog("is smoothed") == 1);

    writeText(root / "assets/flag.obj", "v 0 0 0 1 0 0\nv 1 0 0 1 0 0\nv 0 1 0 1 0 0\nvn 0 0 1\nvt 0 0\nf 1/1/1 2/1/1 3/1/1\n");
    CHECK(Cook::cookFile(AssetFolder::project(), "assets/flag.obj"));
    CHECK(countInLog("assets/flag.obj: the colors of its vertices are not read") == 1);
}

TEST("a box at the end of a chain of ten thousand nodes imports, in glTF and in FBX, and stands under an entity for each") {
    constexpr size_t NODES = 10000;
    const auto root = openCookingProject();
    Gltf gltf;
    const int mesh = addMesh(gltf, boxFaces(LOW, HIGH));
    // The box is at the last node, as fbxText() puts it under the last.
    for (size_t n = 0; n <= NODES; ++n) {
        nlohmann::json node = {{"name", "level" + std::to_string(n)}};
        if (n < NODES) node["children"] = nlohmann::json::array({n + 1});
        else           node["mesh"]     = mesh;
        gltf.add("nodes", std::move(node));
    }
    gltf.add("scenes", {{"nodes", {0}}});
    writeText(root / "assets/chain.gltf", gltf.text());
    writeText(root / "assets/chain.fbx", fbxText(boxFaces(LOW, HIGH), NODES));
    for (const char* ref : {"assets/chain.gltf", "assets/chain.fbx"}) {
        std::printf("  %s\n", ref);
        ResourceManager resources;
        Scene scene;
        const ModelImport made = importModelIntoScene(ref, resources, scene);
        REQUIRE(made.ok);
        const EntityId box = drawing(scene, resources.findByName<MeshAsset>(AssetName::mesh(ref, 0)));
        REQUIRE(box);
        size_t   chain = 0;
        EntityId top   = box;
        HierarchyOperations::forSelfAndAncestors(scene, box, [&](EntityId at) {
            ++chain;
            top = at;
            return true;
        });
        CHECK(chain > NODES);
        CHECK(top == made.root);
    }
}

TEST("a material is seen through where eight bits tell it from solid, by its transmission in glTF as by its opacity in FBX") {
    const auto root = openCookingProject();
    constexpr double STEP = 1.0 / 255.0;
    for (const bool seen : {false, true}) {
        const double through = STEP * (seen ? 0.51 : 0.49);
        Gltf gltf;
        const int glass = gltf.add("materials", {
            {"extensions", {{"KHR_materials_transmission", {{"transmissionFactor", through}}}}},
        });
        gltf.add("nodes", {{"mesh", addMesh(gltf, boxFaces(LOW, HIGH), glass)}});
        gltf.add("scenes", {{"nodes", {0}}});
        const std::string ref = seen ? "assets/glass.gltf" : "assets/solid.gltf";
        writeText(root / ref, gltf.text());
        const auto model = loadSourceModel((root / ref).string(), ref);
        REQUIRE(model);
        CHECK((model->materials[glass].values.type == MaterialType::Transparent) == seen);
        CHECK(isSeenThrough(static_cast<float>(1.0 - through)) == seen);
    }
}

TEST("each of a model's meshes records the material its file gave it, which a level of it keeps") {
    const auto root = openCookingProject();
    Gltf gltf;
    const int red  = gltf.add("materials", {{"name", "red"}});
    const int blue = gltf.add("materials", {{"name", "blue"}});
    // The boxes are told apart by where they stand. The third mesh names no material.
    const float stands[] = {0.0f, 4.0f, 8.0f};
    const int meshes[] = {
        addMesh(gltf, boxFaces(LOW, HIGH), blue),
        addMesh(gltf, boxFaces(LOW + glm::vec3(4.0f, 0.0f, 0.0f), HIGH + glm::vec3(4.0f, 0.0f, 0.0f)), red),
        addMesh(gltf, boxFaces(LOW + glm::vec3(8.0f, 0.0f, 0.0f), HIGH + glm::vec3(8.0f, 0.0f, 0.0f))),
    };
    for (const int mesh : meshes) gltf.add("nodes", {{"mesh", mesh}});
    gltf.add("scenes", {{"nodes", {0, 1, 2}}});
    writeText(root / "assets/dressed.gltf", gltf.text());

    ResourceManager resources;
    Scene scene;
    REQUIRE(importModelIntoScene("assets/dressed.gltf", resources, scene).ok);
    REQUIRE(awaitAsyncLoads(resources));
    std::vector<std::string> named(3);
    resources.forEachOfType<MeshAsset>([&](MeshHandle handle, const MeshAsset& mesh) {
        for (size_t at = 0; at < 3; ++at) {
            if (std::abs(mesh.bounds.min.x - (LOW.x + stands[at])) < 1e-4f) named[at] = mesh.material;
        }
        const EntityId placed = drawing(scene, handle);
        REQUIRE(placed);
        if (!mesh.material.empty()) {
            CHECK(scene.get<Mesh>(placed).material == resources.findByName<MaterialAsset>(mesh.material));
        }
    });
    CHECK(named[0] == "assets/dressed.gltf:mat" + std::to_string(blue));
    CHECK(named[1] == "assets/dressed.gltf:mat" + std::to_string(red));
    CHECK(named[2].empty());

    MeshAsset round = engineShape(EngineShapes::SPHERE);
    round.material = named[0];
    CHECK(decimateMesh(round, 0.3f).mesh.material == named[0]);
}
