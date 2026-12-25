// The engine's own shapes, materials and default scene.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/component/light/light.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "engine_defaults.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/scene_names.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Shape {
    const char* file;
    glm::vec3   boundsMin;
    glm::vec3   boundsMax;
    float       volume;  ///< Of the solid it stands for, or 0 for an open surface that faces +Y.
};

constexpr float PI = 3.14159265f;

const Shape SHAPES[] = {
    {EngineShapes::CUBE, glm::vec3(-0.5f), glm::vec3(0.5f), 1.0f},
    // A ball with a radius of 0.5. The shape's flat facets make it a little smaller.
    {EngineShapes::SPHERE, glm::vec3(-0.5f), glm::vec3(0.5f), 4.0f / 3.0f * PI * 0.125f},
    {EngineShapes::CYLINDER, glm::vec3(-0.5f), glm::vec3(0.5f), PI * 0.25f},
    {EngineShapes::CONE, glm::vec3(-0.5f), glm::vec3(0.5f), PI * 0.25f / 3.0f},
    {EngineShapes::PYRAMID, {-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}, 1.0f / 3.0f},
    {EngineShapes::PLANE, {-0.5f, 0.0f, -0.5f}, {0.5f, 0.0f, 0.5f}, 0.0f},
    {EngineShapes::POOL, {-10.0f, 0.0f, -10.0f}, {10.0f, 0.0f, 10.0f}, 0.0f},
    {EngineShapes::TRIANGLE, {-0.5f, 0.0f, -0.25f}, {0.5f, 0.0f, 0.433f}, 0.0f},
};

glm::vec3 corner(const MeshAsset& mesh, size_t index) { return mesh.vertices[mesh.indices[index]].position; }

glm::vec3 faceOf(const MeshAsset& mesh, size_t i) {
    return glm::cross(corner(mesh, i + 1) - corner(mesh, i), corner(mesh, i + 2) - corner(mesh, i));
}

float signedVolume(const MeshAsset& mesh) {
    double volume = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        volume += glm::dot(corner(mesh, i), glm::cross(corner(mesh, i + 1), corner(mesh, i + 2)));
    }
    return static_cast<float>(volume / 6.0);
}

int openEdges(const MeshAsset& mesh) {
    using Point = std::tuple<long, long, long>;
    const auto point = [](const glm::vec3& p) {
        return Point{std::lround(p.x * 1e4f), std::lround(p.y * 1e4f), std::lround(p.z * 1e4f)};
    };
    std::map<std::pair<Point, Point>, int> edges;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            const Point from = point(corner(mesh, i + k));
            const Point to   = point(corner(mesh, i + (k + 1) % 3));
            if (from == to) continue;  // A sliver at a pole.
            ++edges[{from, to}];
            --edges[{to, from}];
        }
    }
    int open = 0;
    for (const auto& [edge, balance] : edges) open += balance != 0;
    return open;
}

int turnedAway(const MeshAsset& mesh) {
    int away = 0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3 face = faceOf(mesh, i);
        if (glm::length(face) < 1e-8f) continue;
        for (int k = 0; k < 3; ++k) away += glm::dot(face, mesh.vertices[mesh.indices[i + k]].normal) <= 0.0f;
    }
    return away;
}

MaterialAsset engineLook(const std::string& name, ResourceManager& resources) {
    const MaterialHandle look = loadAsset<MaterialAsset>(name, Loader::engine(resources));
    REQUIRE(look);
    return resources.get(look);
}

} // namespace

TEST("every engine shape is the size it names, closed where it is a solid and facing outward") {
    openProject();
    for (const Shape& shape : SHAPES) {
        const MeshAsset mesh = engineShape(shape.file);
        std::printf("  %s\n", shape.file);
        REQUIRE(!mesh.indices.empty());
        CHECK(findMeshFault(mesh).empty());
        CHECK_NEAR(mesh.bounds.min, shape.boundsMin, 1e-3f);
        CHECK_NEAR(mesh.bounds.max, shape.boundsMax, 1e-3f);
        CHECK(turnedAway(mesh) == 0);
        for (const Vertex& v : mesh.vertices) {
            CHECK_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
            CHECK_NEAR(glm::length(glm::vec3(v.tangent)), 1.0f, 1e-3f);
            CHECK_NEAR(glm::dot(v.normal, glm::vec3(v.tangent)), 0.0f, 1e-3f);
            CHECK(std::fabs(v.tangent.w) == 1.0f);
        }
        if (shape.volume > 0.0f) {
            CHECK(openEdges(mesh) == 0);
            // The facets lie inside the curve they follow.
            CHECK(signedVolume(mesh) > shape.volume * 0.95f);
            CHECK(signedVolume(mesh) <= shape.volume * 1.0001f);
        } else {
            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                CHECK(faceOf(mesh, i).y > 0.0f);
            }
        }
    }
}

TEST("the engine's default look is a material's own values, and water and sea are clear, smooth and green-blue") {
    openProject();
    ResourceManager resources;
    const MaterialAsset fresh;
    const MaterialAsset plain = engineLook(EngineDefaults::MATERIAL, resources);
    CHECK(plain.albedo == fresh.albedo);
    CHECK(plain.roughness == fresh.roughness);
    CHECK(plain.metallic == fresh.metallic);
    CHECK(plain.ior == fresh.ior);
    for (const char* name : {EngineDefaults::WATER_LOOK, EngineDefaults::SEA_LOOK}) {
        const MaterialAsset look = engineLook(name, resources);
        CHECK(look.ior == 1.33f);
        CHECK(look.roughness < 0.1f);
        CHECK(look.subsurface > 0.0f);
        CHECK(look.albedo.z > look.albedo.x);
    }
    // A project that takes one of these in takes no image with it.
    const char* const looks[] = {
        EngineDefaults::MATERIAL,
        EngineDefaults::WATER_LOOK,
        EngineDefaults::SEA_LOOK,
        EngineDefaults::Preview::CLAY,
        EngineDefaults::Preview::BONE,
    };
    for (const char* name : looks) {
        const MaterialAsset look = engineLook(name, resources);
#define VKM_TEST_NO_MAP(key, member, slot, usage) CHECK(!look.member);
        VKM_MATERIAL_MAPS(VKM_TEST_NO_MAP)
#undef VKM_TEST_NO_MAP
    }
}

TEST("the engine's default scene is a camera, a sun and a cube, whose files a project takes in with their cooked rows") {
    const std::filesystem::path root = openProject();
    const std::filesystem::path file = AssetFolder::engine().resolve(EngineDefaults::SCENE);
    nlohmann::json doc;
    REQUIRE(Vkm::Engine::readJsonFile(file, doc, "Default scene"));
    const AssetNames names = SceneSerializer::assetNames(doc);
    CHECK(names.size() == 2u);
    for (const auto& [kind, name] : names) {
        const std::string copied = AssetName::fileOf(name);
        REQUIRE(AssetFolder::project().copyFileFrom(AssetFolder::engine(), copied));
        CHECK(readText(root / copied) == readText(AssetFolder::engine().resolve(copied)));
        // No cook is installed here, so a missing row would load nothing.
        CHECK(AssetFolder::project().contains(name));
    }

    Scene scene;
    ResourceManager resources;
    REQUIRE(SceneSerializer::load(scene, resources, file.string()));
    REQUIRE(awaitAsyncLoads(resources));
    CHECK(scene.entityCount() == 3u);
    size_t cameras = 0;
    scene.forEach<Camera>([&](EntityId, const Camera& camera) { cameras += camera.active; });
    CHECK(cameras == 1u);
    size_t suns = 0;
    scene.forEach<Light>([&](EntityId, const Light& light) {
        // Turned into a lamp or a spot it shines too.
        suns += light.type == LightType::Directional && light.radius > 0.0f && light.outerConeAngle > 0.0f;
    });
    CHECK(suns == 1u);
    size_t shown = 0;
    scene.forEach<Mesh>([&](EntityId, const Mesh& mesh) {
        shown += mesh.mesh && mesh.material && !resources.get(mesh.mesh).vertices.empty();
    });
    CHECK(shown == 1u);
}

TEST("a project's own file under the name of an engine's stays when the engine's is asked for, a shorter one too") {
    const std::filesystem::path root = openProject();
    const std::string own = "the project's own cube";
    writeText(root / EngineShapes::CUBE, own);
    CHECK(AssetFolder::project().copyFileFrom(AssetFolder::engine(), EngineShapes::CUBE));
    CHECK(readText(root / EngineShapes::CUBE) == own);
    CHECK(!AssetFolder::project().contains(AssetName::mesh(EngineShapes::CUBE, 0)));
}
