// What the cook and the import do to a mesh: the GPU's order, the lightmap unwrap and the levels of detail.

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "cook/import_settings.h"
#include "cook/mesh_gpu_order.h"
#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/engine_assets.h"
#include "io/project/roots.h"
#include "mesh/lightmap_unwrap.h"
#include "mesh/lod_generator.h"
#include "mesh/mesh_decimate.h"
#include "mesh/xatlas_portable.h"
#include "portable_math.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

namespace {

using Corner = std::tuple<long, long, long, long, long, long, long, long, int, int, long, long>;

Corner cornerOf(const MeshAsset& mesh, uint32_t index) {
    const auto r = [](float v) { return std::lround(v * 1e4f); };
    const Vertex& v   = mesh.vertices[index];
    const int bone    = mesh.skin.empty() ? -1 : mesh.skin[index].bones[0];
    const int weight  = mesh.skin.empty() ? -1 : mesh.skin[index].weights[0];
    const glm::vec2 l = mesh.lightmapUVs.empty() ? glm::vec2(-1.0f) : mesh.lightmapUVs[index];
    return {r(v.position.x), r(v.position.y), r(v.position.z), r(v.normal.x), r(v.normal.y), r(v.normal.z),
            r(v.uv.x),       r(v.uv.y),       bone,            weight,        r(l.x),        r(l.y)};
}

// Each triangle starts at its least corner, so a rotated one compares equal and a flipped one does not.
std::multiset<std::tuple<Corner, Corner, Corner>> trianglesOf(const MeshAsset& mesh) {
    std::multiset<std::tuple<Corner, Corner, Corner>> out;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        Corner c[3] = {cornerOf(mesh, mesh.indices[i]), cornerOf(mesh, mesh.indices[i + 1]),
                       cornerOf(mesh, mesh.indices[i + 2])};
        const int first = static_cast<int>(std::min_element(c, c + 3) - c);
        out.emplace(c[first], c[(first + 1) % 3], c[(first + 2) % 3]);
    }
    return out;
}

MeshAsset scrambled() {
    MeshAsset mesh = engineShape(EngineShapes::SPHERE);
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        mesh.skin.push_back(SkinVertex{{static_cast<uint16_t>(i % 7), 0, 0, 0}, {255, 0, 0, 0}});
    }
    std::vector<uint32_t> shuffled;
    const size_t triangles = mesh.indices.size() / 3;
    for (size_t t = 0; t < triangles; ++t) {
        const size_t from = (t * 37) % triangles;
        shuffled.insert(shuffled.end(), mesh.indices.begin() + from * 3, mesh.indices.begin() + from * 3 + 3);
    }
    mesh.indices = shuffled;
    mesh.vertices.push_back(mesh.vertices[0]);
    mesh.vertices.back().position = glm::vec3(9.0f);
    mesh.skin.push_back(mesh.skin[0]);
    mesh.lightmapUVs.push_back(glm::vec2(0.0f));
    return mesh;
}

int overlapped(const MeshAsset& mesh, int side) {
    std::vector<int> covered(static_cast<size_t>(side * side), 0);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec2 a = mesh.lightmapUVs[mesh.indices[i]] * float(side);
        const glm::vec2 b = mesh.lightmapUVs[mesh.indices[i + 1]] * float(side);
        const glm::vec2 c = mesh.lightmapUVs[mesh.indices[i + 2]] * float(side);
        const float area  = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (!std::isfinite(area) || std::fabs(area) < 1e-9f) continue;
        // Only the texels of the triangle's box, held to the map: a coordinate out of the square is checked apart.
        const glm::vec2  edge(static_cast<float>(side - 1));
        const glm::ivec2 low(glm::clamp(glm::floor(glm::min(a, glm::min(b, c))), glm::vec2(0.0f), edge));
        const glm::ivec2 high(glm::clamp(glm::floor(glm::max(a, glm::max(b, c))), glm::vec2(0.0f), edge));
        for (int y = low.y; y <= high.y; ++y) {
            for (int x = low.x; x <= high.x; ++x) {
                const glm::vec2 p(x + 0.5f, y + 0.5f);
                const float u = ((b.x - p.x) * (c.y - p.y) - (c.x - p.x) * (b.y - p.y)) / area;
                const float v = ((c.x - p.x) * (a.y - p.y) - (a.x - p.x) * (c.y - p.y)) / area;
                const float w = 1.0f - u - v;
                // Texel centers strictly inside. One on an edge that two triangles share is in neither.
                if (u > 1e-4f && v > 1e-4f && w > 1e-4f) ++covered[static_cast<size_t>(y * side + x)];
            }
        }
    }
    return static_cast<int>(std::count_if(covered.begin(), covered.end(), [](int n) { return n > 1; }));
}

} // namespace

TEST("a mesh reordered for the GPU draws the same triangles, its streams moved with its vertices") {
    const MeshAsset before = scrambled();
    MeshAsset mesh = before;
    optimizeMeshForGpu(mesh);
    CHECK(mesh.indices.size() == before.indices.size());
    CHECK(mesh.vertices.size() == before.vertices.size() - 1);  // the unused vertex is dropped
    CHECK(mesh.skin.size() == mesh.vertices.size());
    CHECK(mesh.lightmapUVs.size() == mesh.vertices.size());
    CHECK(findMeshFault(mesh).empty());
    CHECK(trianglesOf(mesh) == trianglesOf(before));
    CHECK(mesh.bounds.min == before.bounds.min);
    CHECK(mesh.bounds.max == before.bounds.max);
    CHECK(mesh.indices != before.indices);
}

TEST("a mesh pass leaves a mesh that it cannot work on as it is, and says why when the mesh is faulty") {
    MeshAsset faulty = engineShape(EngineShapes::CUBE);
    faulty.indices[7] = 999;
    faulty.lightmapUVs.clear();

    MeshAsset reordered = faulty;
    optimizeMeshForGpu(reordered);
    CHECK(reordered.indices == faulty.indices);
    CHECK(reordered.vertices.size() == faulty.vertices.size());

    MeshAsset unwrapped = faulty;
    unwrapLightmap(unwrapped, "faulty");
    CHECK(unwrapped.lightmapUVs.empty());
    CHECK(unwrapped.indices == faulty.indices);

    CHECK(decimateMesh(faulty, 0.5f).mesh.vertices.empty());
    CHECK(countInLog("index 999 is past its 24 vertices") == 2);
    CHECK(!AssetCook::writeMesh(Vkm::Test::scratch() / "faulty.vkmc", reordered));
    CHECK(countInLog("index 999 is past its 24 vertices") == 3);

    // A decimation gives nothing instead of a copy. A copy would carry the source's name, so adding it would replace the source.
    MeshAsset skinned = engineShape(EngineShapes::CUBE);
    skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshAsset flat   = engineShape(EngineShapes::TRIANGLE);
    for (const auto& [mesh, ratio] : std::vector<std::pair<MeshAsset, float>>{
             {skinned, 0.5f}, {flat, 0.5f}, {sphere, 0.0f}, {sphere, 1.0f}, {sphere, 1.5f}}) {
        std::printf("  %zu corners to a share of %.1f\n", mesh.indices.size(), static_cast<double>(ratio));
        const MeshAsset out = decimateMesh(mesh, ratio).mesh;
        CHECK(out.vertices.empty());
        CHECK(out.indices.empty());
        CHECK(out.name().empty());
    }
}

TEST("an unwrapped mesh's lightmap coordinates lie in the unit square, no two triangles on one texel") {
    const std::pair<const char*, MeshAsset> shapes[] = {
        {"cube", engineShape(EngineShapes::CUBE)},
        {"sphere", engineShape(EngineShapes::SPHERE)},
        {"cylinder", engineShape(EngineShapes::CYLINDER)},
        {"plane", engineShape(EngineShapes::PLANE)},
    };
    for (const auto& [name, made] : shapes) {
        std::printf("  %s\n", name);
        MeshAsset mesh = made;
        unwrapLightmap(mesh, name);
        REQUIRE(mesh.lightmapUVs.size() == mesh.vertices.size());
        CHECK(findMeshFault(mesh).empty());
        for (const glm::vec2& uv : mesh.lightmapUVs) {
            CHECK(uv.x >= 0.0f);
            CHECK(uv.x <= 1.0f);
            CHECK(uv.y >= 0.0f);
            CHECK(uv.y <= 1.0f);
        }
        CHECK(overlapped(mesh, static_cast<int>(MeshAsset::LIGHTMAP_PACK_TEXELS)) == 0);
        // A seam splits a vertex, and both halves keep its position.
        CHECK(mesh.indices.size() == made.indices.size());
        std::multiset<std::tuple<long, long, long>> surface, kept;
        for (const uint32_t i : made.indices) {
            const glm::vec3 p = made.vertices[i].position;
            surface.emplace(std::lround(p.x * 1e4f), std::lround(p.y * 1e4f), std::lround(p.z * 1e4f));
        }
        for (const uint32_t i : mesh.indices) {
            const glm::vec3 p = mesh.vertices[i].position;
            kept.emplace(std::lround(p.x * 1e4f), std::lround(p.y * 1e4f), std::lround(p.z * 1e4f));
        }
        CHECK(kept == surface);
    }

    MeshAsset skinned = engineShape(EngineShapes::CUBE);
    skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
    skinned.lightmapUVs.clear();  // the cook's own coordinates, which a skinned mesh never has
    unwrapLightmap(skinned, "skinned");
    CHECK(skinned.lightmapUVs.empty());
    CHECK(skinned.vertices.size() == 24);
}

TEST("models cooked and unwrapped at once, each reporting a refused setting once, come out as one done alone") {
    // If two threads shared one list of errors unguarded, two unwraps could get the same memory. TSan reports such sharing here.
    constexpr size_t MODELS = 12;
    const fs::path root     = openCookingProject();
    fs::create_directories(root / Roots::Folder::assets);
    const auto fileOf = [](size_t i) { return "assets/ball" + std::to_string(i) + ".glb"; };
    for (size_t i = 0; i <= MODELS; ++i) {
        fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, root / fileOf(i));
        writeText(root / (fileOf(i) + ".import"), R"({"tiling": 2})");
    }
    const auto made = [&](size_t i) {
        return Cook::cookFile(AssetFolder::project(), fileOf(i)) && unwrapped(fileOf(i) + ":mesh0");
    };
    REQUIRE(made(MODELS));
    std::atomic<size_t>      whole{0};
    std::vector<std::thread> threads;
    for (size_t i = 0; i < MODELS; ++i) threads.emplace_back([&, i] { whole += made(i); });
    for (std::thread& thread : threads) thread.join();
    REQUIRE(whole == MODELS);

    ResourceManager         resources;
    std::vector<MeshHandle> meshes;
    for (size_t i = 0; i <= MODELS; ++i) {
        meshes.push_back(loadAsset<MeshAsset>(fileOf(i) + ":mesh0", resources));
    }
    REQUIRE(awaitAsyncLoads(resources));
    const MeshAsset& alone = resources.get(meshes[MODELS]);
    REQUIRE(!alone.lightmapUVs.empty());
    for (const MeshHandle& mesh : meshes) CHECK(trianglesOf(resources.get(mesh)) == trianglesOf(alone));
    // Each cook reports the settings, and the unwrap after it does not again.
    CHECK(drainErrorReports().size() == MODELS + 1);
}

TEST("a model's coarser levels follow the list in its settings, which generateLOD adds to, and a fresh cook makes them the same") {
    const fs::path root  = openCookingProject();
    const fs::path model = root / "assets/rock.glb";
    const fs::path file  = AssetName::settingsOf(model.string());
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, model);
    const std::string base = "assets/rock.glb:mesh0";
    ResourceManager resources;
    const MeshHandle source = loadAsset<MeshAsset>(base, resources);
    REQUIRE(source);
    REQUIRE(awaitAsyncLoads(resources));

    const std::vector<LODLevel> made = generateLOD(resources, source, 2);
    REQUIRE(made.size() == 2);
    size_t above = resources.get(source).indices.size();
    float  from  = 0.0f;
    for (size_t i = 0; i < made.size(); ++i) {
        std::printf("  level %zu\n", i + 1);
        REQUIRE(resources.isAlive(made[i].mesh));
        const MeshAsset& level = resources.get(made[i].mesh);
        CHECK(level.name() == LOD::levelName(base, static_cast<uint32_t>(i + 1)));
        CHECK(resources.findByName<MeshAsset>(level.name()) == made[i].mesh);
        CHECK(level.indices.size() < above);
        CHECK(level.indices.size() > 0);
        CHECK(findMeshFault(level).empty());
        CHECK(glm::all(glm::greaterThanEqual(level.bounds.min, resources.get(source).bounds.min)));
        CHECK(glm::all(glm::lessThanEqual(level.bounds.max, resources.get(source).bounds.max)));
        CHECK(made[i].fromDistance > from);
        from  = made[i].fromDistance;
        above = level.indices.size();
    }
    CHECK(ImportSettings::of(model).lods.at("mesh0").size() == 2u);

    // Shares that a person chose, unlike those that generateLOD starts with. They stay, and more come after them.
    writeText(file, R"({"lods": {"mesh0": [0.6, 0.4], "mesh0:lod1": [0.5], "mesh5": [0.5]}})");
    const std::string kept = readText(file);
    CHECK(generateLOD(resources, source, 1).size() == 1u);
    CHECK(readText(file) == kept);
    const std::vector<LODLevel> levels = generateLOD(resources, source, 3);
    REQUIRE(levels.size() == 3u);
    const std::vector<float> shares = ImportSettings::of(model).lods.at("mesh0");
    REQUIRE(shares.size() == 3u);
    CHECK(shares[0] == 0.6f);
    CHECK(shares[1] == 0.4f);
    CHECK(shares[2] < shares[1]);

    AssetFolder& folder = AssetFolder::project();
    for (size_t i = 0; i < levels.size(); ++i) {
        const std::string name = LOD::levelName(base, static_cast<uint32_t>(i + 1));
        std::printf("  %s\n", name.c_str());
        ResourceManager fresh;
        REQUIRE(loadAsset<MeshAsset>(name, fresh));
        REQUIRE(awaitAsyncLoads(fresh));
        const std::optional<TableRow> row = folder.find(name, "");
        REQUIRE(row);
        MeshAsset level = resources.get(levels[i].mesh);
        optimizeMeshForGpu(level);
        const fs::path ours = Vkm::Test::scratch() / "level.vkmc";
        REQUIRE(AssetCook::writeMesh(ours, level));
        CHECK(readText(ours) == readText(folder.cookedFile(row->cooked)));
    }
    // A level can have levels of its own.
    const std::vector<std::string> names = {base, base + ":lod1", base + ":lod1:lod1", base + ":lod2", base + ":lod3"};
    CHECK(folder.namesOf(AssetType::Mesh) == names);
    ResourceManager fresh;
    const MeshHandle ofLevel = loadAsset<MeshAsset>(names[2], fresh);
    REQUIRE(awaitAsyncLoads(fresh));
    CHECK(fresh.get(ofLevel).indices.size() < resources.get(levels[0].mesh).indices.size());
    CHECK(countInLog("its levels of 'mesh5' name no mesh of the file") == 1);

    // A mesh of no model file has no settings to keep its levels in, and one triangle has no level.
    CHECK(generateLOD(resources, resources.add(engineShape(EngineShapes::SPHERE), "rock"), 1).size() == 1u);
    CHECK(countInLog("'rock' is no part of a model file") == 1);
    CHECK(generateLOD(resources, resources.add(engineShape(EngineShapes::TRIANGLE), "flat"), 3).empty());
    CHECK(generateLOD(resources, MeshHandle{}, 2).empty());
}
