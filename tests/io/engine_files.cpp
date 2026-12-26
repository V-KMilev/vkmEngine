// The engine's own shapes, materials and default scene.

#include <filesystem>
#include <string>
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
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/async_loader/async_loader_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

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

TEST("an engine's file that a killed copy or a power cut left short, or full of zeros, is copied again as a project takes it in") {
    const std::filesystem::path root = openProject();
    const std::filesystem::path file = root / EngineShapes::CUBE;
    const std::string whole = readText(AssetFolder::engine().resolve(EngineShapes::CUBE));
    const std::string half  = whole.substr(0, whole.size() / 2);
    for (const std::string& left : {half, std::string(whole.size(), '\0'), half + std::string(whole.size() - half.size(), '\0')}) {
        writeText(file, left);
        CHECK(AssetFolder::project().copyFileFrom(AssetFolder::engine(), EngineShapes::CUBE));
        CHECK(readText(file) == whole);
        CHECK(AssetFolder::project().contains(AssetName::mesh(EngineShapes::CUBE, 0)));
        REQUIRE(AssetFolder::project().dropFile(EngineShapes::CUBE));
    }
}
