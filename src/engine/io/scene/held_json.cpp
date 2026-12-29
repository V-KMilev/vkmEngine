#include "io/scene/held_json.h"

#include <utility>

#include <nlohmann/json.hpp>

#include "io/json/json_file.h"
#include "io/json/json_number.h"
#include "io/scene/entity_places.h"

namespace Vkm::Engine {

namespace {

constexpr const char* ENTITY_KEY = "entity";

} // namespace

nlohmann::json entityToJson(uint32_t number) {
    return {{ENTITY_KEY, number}};
}

std::optional<uint32_t> entityNumber(const nlohmann::json& value) {
    if (!value.is_object() || value.size() != 1) return std::nullopt;
    const auto number = value.find(ENTITY_KEY);
    if (number == value.end() || !number->is_number_unsigned() || !fitsIn<uint32_t>(*number)) return std::nullopt;
    return number->get<uint32_t>();
}

void replaceEntities(nlohmann::json& value, const std::function<nlohmann::json(uint32_t number)>& replace) {
    if (const std::optional<uint32_t> number = entityNumber(value)) {
        value = replace(*number);
        return;
    }
    if (!value.is_structured()) return;
    for (nlohmann::json& inner : value) replaceEntities(inner, replace);
}

HeldJson jsonToText(nlohmann::json value, const EntityResolver& entities) {
    EntityPlaces places;
    const EntityNamer place(places);
    replaceEntities(value, [&](uint32_t number) { return entityToJson(place(entities(number))); });
    return {value.dump(), places.entities()};
}

nlohmann::json textToJson(const HeldJson& held, const EntityNamer& entities) {
    nlohmann::json value = parseJson(held.text);
    EntityPlaces places(held.entities);
    const EntityResolver at(places);
    replaceEntities(value, [&](uint32_t place) { return entityToJson(entities(at(place))); });
    return value;
}

} // namespace Vkm::Engine
