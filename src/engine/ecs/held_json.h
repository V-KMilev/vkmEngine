#pragma once

#include <string>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief A value kept as JSON text, because its type is not known while the game's code is not built.
 *
 * An entity in the text says itself that it is one (io/scene/held_json.h). Its number is its place in `entities`, from 1.
 */
struct HeldJson {
    std::string           text;
    std::vector<EntityId> entities = {};
};

} // namespace Vkm::Engine
