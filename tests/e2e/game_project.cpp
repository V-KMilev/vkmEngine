#include "e2e/game_project.h"

#include <filesystem>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/scene.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/world.h"

namespace Vkm::Test {

std::string copyShape(const std::string& shape, const std::string& as) {
    const std::filesystem::path engine = shape;
    const std::string file = (engine.parent_path() / (as + engine.extension().string())).generic_string();
    const std::filesystem::path to = Engine::Roots::projectRoot() / file;
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    const auto over = std::filesystem::copy_options::overwrite_existing;
    REQUIRE(std::filesystem::copy_file(engineDir() / shape, to, over, ec));
    return Engine::AssetName::mesh(file, 0);
}

void authorScene(const std::string& file, const std::vector<Placed>& placed) {
    World author;
    for (const Placed& each : placed) {
        const Engine::EntityId id = author.scene.createEntity();
        author.scene.add(id, Engine::makeName(each.name));
        Engine::Transform at;
        at.position = each.position;
        author.scene.add(id, at);
        if (!each.mesh.empty()) {
            Engine::Mesh mesh;
            mesh.mesh = author.resources.add(Engine::MeshAsset{}, each.mesh);
            if (!each.material.empty()) {
                mesh.material = author.resources.add(Engine::MaterialAsset{}, each.material);
            }
            author.scene.add(id, mesh);
        }
        nlohmann::json script;
        const auto addBehavior = [&script](const std::string& type, const nlohmann::json& fields) {
            nlohmann::json behavior;
            behavior["type"]       = type;
            behavior["properties"] = fields;
            script["behaviors"].push_back(behavior);
        };
        if (each.speed != 0.0f) addBehavior("Counter", {{"speed", each.speed}, {"label", each.name}});
        if (!each.behavior.empty()) addBehavior(each.behavior, nlohmann::json::object());
        if (!script.is_null()) {
            Engine::ScriptComponent component;
            Engine::EntityPlaces noEntities;
            Engine::ComponentSerializer::load(script, component, {author.resources, noEntities});
            author.scene.add(id, std::move(component));
        }
    }
    const std::string path = (Engine::Roots::projectRoot() / file).string();
    REQUIRE(Engine::SceneSerializer::save(author.scene, author.resources, path));
}

Engine::EntityId entityNamed(const Engine::Scene& scene, const std::string& name) {
    return Engine::findLowestSlot<Engine::Name>(scene, [&](Engine::EntityId, const Engine::Name& named) {
        return name == named.value;
    });
}

} // namespace Vkm::Test
