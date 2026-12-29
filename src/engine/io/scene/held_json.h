#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include <nlohmann/json_fwd.hpp>

#include "ecs/held_json.h"
#include "io/scene/entity_mapping.h"

namespace Vkm::Engine {

/**
 * @brief An entity in JSON that can be read without knowing the type of the field: `{"entity": number}`.
 *
 * A behavior's properties and the overrides of an instance have it. A component's own record has the plain number.
 *
 * @param number The entity's number in the file. Zero means none.
 */
nlohmann::json entityToJson(uint32_t number);

/// The number that entityToJson() wrote, or nothing when @p value is no entity.
std::optional<uint32_t> entityNumber(const nlohmann::json& value);

/**
 * @brief Replace each entity in a value.
 *
 * @param value   Searched at any depth.
 * @param replace Gets the entity's number and returns the JSON that takes its place.
 */
void replaceEntities(nlohmann::json& value, const std::function<nlohmann::json(uint32_t number)>& replace);

/**
 * @brief Keep a value of a file as text.
 *
 * @param value    What the file has.
 * @param entities Finds the entities by the file's numbers.
 */
HeldJson jsonToText(nlohmann::json value, const EntityResolver& entities);

/**
 * @brief The value that jsonToText() made a text of.
 *
 * @param held     The text and its entities.
 * @param entities Gives each entity the number that it has in the file.
 * @throws nlohmann::json::parse_error When the text is not JSON.
 */
nlohmann::json textToJson(const HeldJson& held, const EntityNamer& entities);

} // namespace Vkm::Engine
