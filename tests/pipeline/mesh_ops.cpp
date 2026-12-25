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

TEST("a mesh pass given a faulty mesh leaves it as it is and says why") {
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

TEST("the unwrap's own sine, cosine, arc cosine and arc tangent are within a float's last bit") {
    // The C library's float functions differ in their last bit between platforms. These are compared with its double functions, rounded to float.
    const auto close = [](double ours, double exact) {
        const float rounded = static_cast<float>(exact);
        return std::fabs(static_cast<float>(ours) - rounded)
            <= std::nextafter(std::fabs(rounded), INFINITY) - std::fabs(rounded);
    };
    int wrong = 0;
    // One turn each way, and the last turn of each end of what they take.
    const double TURN = glm::two_pi<double>();
    const double END  = PortableMath::Detail::MAX_QUARTERS * glm::half_pi<double>();
    for (int i = -4000; i <= 4000; ++i) {
        const double turned = i / 4000.0 * TURN;
        for (const double angle : {turned, i < 0 ? -END - turned : END - turned}) {
            wrong += !close(PortableMath::sin(angle), std::sin(angle));
            wrong += !close(PortableMath::cos(angle), std::cos(angle));
        }
        const double c = static_cast<double>(static_cast<float>(i) / 4000.0f);
        wrong += !close(PortableMath::acos(c), std::acos(c));
        for (const double x : {-1.5, -0.3, 0.0, 0.7, 2.0}) {
            wrong += !close(PortableMath::atan2(c, x), std::atan2(c, x));
        }
    }
    CHECK(wrong == 0);
}

TEST("the cook's own root is within a float's last bit of the C library's power, as sRGB mips take it") {
    // Decoding an sRGB texel computes x^2.4 as x^2 times the fifth root of x^2.
    const auto close = [](double ours, double exact) {
        const float rounded = static_cast<float>(exact);
        return std::fabs(static_cast<float>(ours) - rounded)
            <= std::nextafter(std::fabs(rounded), INFINITY) - std::fabs(rounded);
    };
    int wrong = 0;
    for (int i = 0; i <= 4000; ++i) {
        const double x = 0.05 + 0.95 * i / 4000.0;
        wrong += !close(PortableMath::root(x * x, 5), std::pow(x * x, 0.2));
        wrong += !close(x * x * PortableMath::root(x * x, 5), std::pow(x, 2.4));
    }
    for (const int n : {1, 2, 3, 12}) wrong += !close(PortableMath::root(0.3, n), std::pow(0.3, 1.0 / n));
    CHECK(wrong == 0);
}

TEST("the unwrap's sort puts a row in order with a compare that answers 1 or 0, as its solver's does") {
    // Such a compare returns 0 both for "equal" and for "comes before", so a C library's qsort may leave the row out of order.
    struct Coefficient {
        uint32_t index;
        double   value;
    };
    std::vector<Coefficient> row;
    for (const uint32_t index : {7u, 2u, 9u, 0u, 5u, 3u, 8u, 1u}) row.push_back({index, index * 0.5});
    // 1 when the first comes after the second, otherwise 0.
    const auto after = [](const void* a, const void* b) {
        const auto& first  = *static_cast<const Coefficient*>(a);
        const auto& second = *static_cast<const Coefficient*>(b);
        return static_cast<int>(first.index > second.index);
    };
    xatlas::internal::qsort(row.data(), row.size(), sizeof(Coefficient), after);
    CHECK(std::is_sorted(row.begin(), row.end(), [](const Coefficient& a, const Coefficient& b) {
        return a.index < b.index;
    }));
    CHECK(std::all_of(row.begin(), row.end(), [](const Coefficient& c) { return c.value == c.index * 0.5; }));
}

TEST("generateLOD names its levels as parts of the mesh's file and writes them in its settings, which a fresh cook makes the same") {
    const fs::path root = openCookingProject();
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, root / "assets/rock.glb");
    const std::string base = "assets/rock.glb:mesh0";
    ResourceManager resources;
    const MeshHandle source = loadAsset<MeshAsset>(base, resources);
    REQUIRE(source);
    REQUIRE(awaitAsyncLoads(resources));
    const size_t sourceTriangles = resources.get(source).indices.size() / 3;

    const std::vector<LODLevel> levels = generateLOD(resources, source, 2);
    REQUIRE(levels.size() == 2);
    size_t above = sourceTriangles;
    float  from  = 0.0f;
    for (size_t i = 0; i < levels.size(); ++i) {
        REQUIRE(resources.isAlive(levels[i].mesh));
        const MeshAsset& level = resources.get(levels[i].mesh);
        std::printf(
            "  level %zu: %zu triangles, from %.2f\n",
            i + 1,
            level.indices.size() / 3,
            static_cast<double>(levels[i].fromDistance)
        );
        CHECK(level.name() == LOD::levelName(base, static_cast<uint32_t>(i + 1)));
        CHECK(resources.findByName<MeshAsset>(level.name()) == levels[i].mesh);
        CHECK(level.indices.size() / 3 < above);
        CHECK(level.indices.size() / 3 > 0);
        CHECK(findMeshFault(level).empty());
        CHECK(glm::all(glm::greaterThanEqual(level.bounds.min, resources.get(source).bounds.min)));
        CHECK(glm::all(glm::lessThanEqual(level.bounds.max, resources.get(source).bounds.max)));
        CHECK(levels[i].fromDistance > from);
        from  = levels[i].fromDistance;
        above = level.indices.size() / 3;
    }

    const ImportSettings settings = ImportSettings::of(root / "assets/rock.glb");
    REQUIRE(settings.lods.count("mesh0") == 1);
    CHECK(settings.lods.at("mesh0").size() == 2u);

    for (size_t i = 0; i < levels.size(); ++i) {
        const std::string name = LOD::levelName(base, static_cast<uint32_t>(i + 1));
        ResourceManager fresh;
        const MeshHandle loaded = loadAsset<MeshAsset>(name, fresh);
        REQUIRE(loaded);
        REQUIRE(awaitAsyncLoads(fresh));
        const std::optional<TableRow> row = AssetFolder::project().find(name, "");
        REQUIRE(row);
        MeshAsset made = resources.get(levels[i].mesh);
        optimizeMeshForGpu(made);
        const fs::path ours = Vkm::Test::scratch() / "level.vkmc";
        REQUIRE(AssetCook::writeMesh(ours, made));
        CHECK(readText(ours) == readText(AssetFolder::project().cookedFile(row->cooked)));
        CHECK(fresh.get(loaded).indices.size() == made.indices.size());
    }

    // A mesh of no model file has no settings to keep its levels in.
    const MeshHandle made = resources.add(engineShape(EngineShapes::SPHERE), "rock");
    CHECK(generateLOD(resources, made, 1).size() == 1u);
    CHECK(countInLog("'rock' is no part of a model file") == 1);
}

TEST("generateLOD keeps the levels that the mesh's file lists: fewer leave its settings as they were, and more come after them") {
    const fs::path root  = openCookingProject();
    const fs::path model = root / "assets/rock.glb";
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, model);
    const fs::path file = AssetName::settingsOf(model.string());
    // Shares that a person chose, unlike those that generateLOD starts with.
    writeText(file, R"({"lods": {"mesh0": [0.6, 0.4]}})");
    const std::string kept = readText(file);
    ResourceManager resources;
    const MeshHandle source = loadAsset<MeshAsset>("assets/rock.glb:mesh0", resources);
    REQUIRE(source);
    REQUIRE(awaitAsyncLoads(resources));

    const std::vector<LODLevel> one = generateLOD(resources, source, 1);
    REQUIRE(one.size() == 1u);
    CHECK(readText(file) == kept);

    const std::vector<LODLevel> three = generateLOD(resources, source, 3);
    REQUIRE(three.size() == 3u);
    CHECK(three[0].mesh == one[0].mesh);
    CHECK(resources.get(three[2].mesh).name() == "assets/rock.glb:mesh0:lod3");
    const std::vector<float> shares = ImportSettings::of(model).lods.at("mesh0");
    REQUIRE(shares.size() == 3u);
    CHECK(shares[0] == 0.6f);
    CHECK(shares[1] == 0.4f);
    CHECK(shares[2] < shares[1]);
}

TEST("generateLOD reports settings that do not parse and leaves them as they are, so its levels last this session only") {
    const fs::path root  = openCookingProject();
    const fs::path model = root / "assets/rock.glb";
    fs::create_directories(root / Roots::Folder::assets);
    fs::copy_file(Roots::engineRoot() / EngineShapes::SPHERE, model);
    ResourceManager resources;
    const MeshHandle source = loadAsset<MeshAsset>("assets/rock.glb:mesh0", resources);
    REQUIRE(source);
    REQUIRE(awaitAsyncLoads(resources));
    // A comma is missing.
    const fs::path    file  = AssetName::settingsOf(model.string());
    const std::string typed = R"({"lods": {"mesh0": [0.6 0.4]}})";
    writeText(file, typed);
    drainErrorReports();

    CHECK(generateLOD(resources, source, 1).size() == 1u);
    CHECK(readText(file) == typed);
    const std::vector<ErrorReport> said = drainErrorReports();
    REQUIRE(said.size() == 1u);
    CHECK(said[0].source == "assets/rock.glb.import");
}

TEST("a mesh with nothing to simplify gains no level, and decimation never hands back a copy") {
    ResourceManager resources;
    const MeshHandle triangle = resources.add(engineShape(EngineShapes::TRIANGLE), "flat");
    CHECK(generateLOD(resources, triangle, 3).empty());
    CHECK(generateLOD(resources, MeshHandle{}, 2).empty());

    // A copy would carry the source's name, so adding it would replace the source.
    MeshAsset skinned = engineShape(EngineShapes::CUBE);
    skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
    const MeshAsset flat   = engineShape(EngineShapes::TRIANGLE);
    for (const auto& [mesh, ratio] : std::vector<std::pair<MeshAsset, float>>{
             {skinned, 0.5f}, {flat, 0.5f}, {sphere, 0.0f}, {sphere, 1.0f}, {sphere, 1.5f}}) {
        const MeshAsset out = decimateMesh(mesh, ratio).mesh;
        CHECK(out.vertices.empty());
        CHECK(out.indices.empty());
        CHECK(out.name().empty());
    }
    const Decimation half = decimateMesh(sphere, 0.5f);
    CHECK(!half.mesh.indices.empty());
    CHECK(half.mesh.indices.size() < sphere.indices.size());
    CHECK(half.error > 0.0f);
}
