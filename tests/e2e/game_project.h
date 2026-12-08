#pragma once

// A small game project, made the way its author would make it. The engine's shapes are copied into its assets, as the editor's Create does. Its scene holds crates, each with a mesh, a material and the fixture module's Counter, and is saved as the editor saves one.

#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {
class Scene;
}

namespace Vkm::Test {

/**
 * @brief Copy the engine's shape file @p shape into the open project under the name @p as.
 *
 * It goes into the same folder that the engine keeps it in, and replaces any file there.
 *
 * @param shape One of the engine's shapes, as EngineShapes names them.
 * @param as    The copy's name, without its extension.
 * @return The name of its mesh.
 */
std::string copyShape(const std::string& shape, const std::string& as);

/**
 * @brief An entity that a scene starts with: its name, its place and its mesh by name.
 *
 * A @p speed other than 0 gives it a Counter with that speed. It can also have a material, by name, and one more of the fixture module's behaviors, by type.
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
void authorScene(const std::string& file, const std::vector<Placed>& placed);

/**
 * @brief The entity of @p scene that is named @p name, or null when there is none.
 *
 * The one in the lowest slot wins.
 */
Engine::EntityId entityNamed(const Engine::Scene& scene, const std::string& name);

} // namespace Vkm::Test
