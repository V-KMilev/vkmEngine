#pragma once

// A small game project, made the way its author would make it. The engine's shapes are copied into its assets, as the editor's Create does. Its scene holds crates, each with a mesh, a material and the fixture module's Counter, and is saved as the editor saves one.

#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/world.h"

namespace Vkm::Test {

/**
 * @brief Copy the engine's shape file @p shape into the open project under the name @p as. It goes into the same folder that the engine keeps it in, and replaces any file there.
 *
 * @param shape One of the engine's shapes, as EngineDefaults::Shapes names them.
 * @param as    The copy's name, without its extension.
 * @return The name of its mesh.
 */
inline std::string copyShape(const std::string& shape, const std::string& as) {
    const std::filesystem::path engine = shape;
    const std::string file = (engine.parent_path() / (as + engine.extension().string())).generic_string();
    const std::filesystem::path to = Engine::Roots::projectRoot() / file;
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    const auto over = std::filesystem::copy_options::overwrite_existing;
    REQUIRE(std::filesystem::copy_file(engineDir() / shape, to, over, ec));
    return Engine::AssetName::mesh(file, 0);
}

/**
 * @brief An entity that a scene starts with: its name, its place and its mesh by name. A @p speed other than 0 gives it a Counter with that speed. It can also have a material, by name, and one more of the fixture module's behaviors, by type.
 */
struct Placed {
    std::string name;
    std::string mesh;
    glm::vec3   position{0.0f};
    float       speed    = 0.0f;
    std::string material = "";
    std::string behavior = "";
};

/**
 * @brief Save a scene of @p placed at @p file in the open project.
 *
 * No module and no asset is loaded for this. A behavior is written by its type and its fields, and a mesh or a material by its name. Their files and a cook make the real assets.
 */
inline void authorScene(const std::string& file, const std::vector<Placed>& placed) {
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
            Engine::ComponentSerializer::load(script, component, author.resources);
            author.scene.add(id, std::move(component));
        }
    }
    const std::string path = (Engine::Roots::projectRoot() / file).string();
    REQUIRE(Engine::SceneSerializer::save(author.scene, author.resources, path));
}

/// The entity of @p scene that is named @p name, or null when there is none. The one in the lowest slot wins.
inline Engine::EntityId entityNamed(const Engine::Scene& scene, const std::string& name) {
    return Engine::findLowestSlot<Engine::Name>(scene, [&](const Engine::Name& named) {
        return name == named.value;
    });
}

} // namespace Vkm::Test
