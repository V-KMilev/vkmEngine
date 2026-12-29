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
    CHECK(countInLog("index 999 is past its 24 vertices") == 1);
    CHECK(!AssetCook::writeMesh(Vkm::Test::scratch() / "faulty.vkmc", reordered));
    CHECK(countInLog("index 999 is past its 24 vertices") == 2);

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

TEST("a level is drawn from where its error is a pixel on, never from nearer than the one before it, and not at all when it is hardly coarser") {
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const std::vector<MeshAsset> levels = makeLevels(sphere, {0.95f, 0.5f, 0.45f, 0.125f});
    REQUIRE(levels.size() == 4u);
    CHECK(std::isinf(levels[0].drawnFrom));
    CHECK(levels[1].drawnFrom == MeshAsset::distanceSpanning(decimateMesh(sphere, 0.5f).error));
    CHECK(std::isinf(levels[2].drawnFrom));
    CHECK(levels[3].drawnFrom > levels[1].drawnFrom);
    CHECK(std::isfinite(levels[3].drawnFrom));

    // Nothing can be taken away from one triangle.
    const std::vector<MeshAsset> whole = makeLevels(engineShape(EngineShapes::TRIANGLE), {0.5f});
    REQUIRE(whole.size() == 1u);
    CHECK(whole[0].indices.size() == 3u);
    CHECK(std::isinf(whole[0].drawnFrom));
}

TEST("a mesh has the coarser levels that its model's settings list, and a number of levels given to it changes the list and keeps the shares that a person chose") {
    const fs::path root  = openCookingProject();
    const fs::path model = root / "assets/rock.glb";
    const fs::path file  = AssetName::settingsOf(model.string());
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, model);
    const std::string base = "assets/rock.glb:mesh0";
    ResourceManager resources;
    const MeshHandle rock = loadAsset<MeshAsset>(base, resources);
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(resources.get(rock).levels.empty());
    const auto give = [&](uint32_t count) {
        setLevelCount(resources, rock, count);
        REQUIRE(awaitAsyncLoads(resources));
        return resources.get(rock).levels;
    };
    const auto shares = [&] { return ImportSettings::of(model).lods["mesh0"]; };

    const std::vector<MeshHandle> made = give(2);
    REQUIRE(made.size() == 2u);
    REQUIRE(shares().size() == 2u);
    CHECK(shares()[1] < shares()[0]);
    const MeshAsset& full = resources.get(rock);
    size_t above = full.indices.size();
    for (size_t i = 0; i < made.size(); ++i) {
        std::printf("  level %zu\n", i + 1);
        const MeshAsset& level = resources.get(made[i]);
        CHECK(level.name() == AssetName::level(base, static_cast<uint32_t>(i + 1)));
        CHECK(level.indices.size() < above);
        CHECK(glm::all(glm::greaterThanEqual(level.bounds.min, full.bounds.min)));
        CHECK(glm::all(glm::lessThanEqual(level.bounds.max, full.bounds.max)));
        CHECK(std::isfinite(level.drawnFrom));
        above = level.indices.size();
    }

    // Shares that a person chose, unlike those that a number starts with.
    writeText(file, R"({"lods": {"mesh0": [0.6, 0.4], "mesh0:lod1": [0.5], "mesh5": [0.5]}})");
    const size_t half = resources.get(made[0]).indices.size();
    CHECK(give(3).size() == 3u);
    REQUIRE(shares().size() == 3u);
    CHECK(shares()[0] == 0.6f);
    CHECK(shares()[1] == 0.4f);
    CHECK(shares()[2] < 0.4f);
    CHECK(resources.get(made[0]).indices.size() > half);
    // A level has no levels of its own.
    for (const std::string part : {"mesh0:lod1", "mesh5"}) {
        CHECK(countInLog("its levels of '" + part + "' name no mesh of the file") == 1);
    }

    // A terrain keeps the levels of its plants until this number moves.
    const uint64_t revision = resources.revision<MeshAsset>();
    CHECK(give(0).empty());
    CHECK(resources.revision<MeshAsset>() != revision);
    CHECK(give(1) == std::vector<MeshHandle>{made[0]});
    AssetFolder& folder = AssetFolder::project();
    CHECK(folder.namesOf(AssetType::Mesh) == (std::vector<std::string>{base, base + ":lod1"}));
    // One that is gone, and that something still holds, is no asset that does not cook.
    CHECK(Cook::cookAsset(folder, AssetType::Mesh, base + ":lod3", {}));

    // A list that changed by itself, as in another copy of the project.
    saveAgain(file, [&] { writeText(file, R"({"lods": {"mesh0": [0.5, 0.2]}})"); });
    ResourceManager later;
    const MeshHandle again = loadAsset<MeshAsset>(base, later);
    REQUIRE(awaitAsyncLoads(later));
    CHECK(later.get(again).levels.size() == 2u);

    writeText(file, "[]");
    CHECK(give(4) == std::vector<MeshHandle>{made[0]});
    CHECK(readText(file) == "[]");
    CHECK(countInLog("so the mesh keeps the coarser copies that it has") == 1);
}
