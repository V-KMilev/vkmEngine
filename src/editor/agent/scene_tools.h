#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

struct AgentCall;

/**
 * @brief The tools of an agent that concern the open scene (agentTools).
 *
 * An entity goes by its number, which is its slot, as in the scene's file. Each tool throws an AgentRefusal when it cannot do what was asked.
 */
namespace SceneTools {

struct FindArguments {
    std::optional<std::string> name;
    std::optional<std::string> component;
    std::optional<glm::vec3>   place;
    std::optional<float>       within;
    std::optional<uint32_t>    under;
};

struct ReadArguments {
    std::vector<uint32_t>                   entities;
    std::optional<std::vector<std::string>> components;
};

/// A line for each entity that fits all that was given, in the order of their numbers.
std::string find(AgentCall& call, const FindArguments& given);

/// A line of JSON for each entity, with its components as the scene's file has them.
std::string read(AgentCall& call, const ReadArguments& given);

} // namespace SceneTools

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::SceneTools::FindArguments)
    VKM_F(name, "Only entities with this text in their name, in any case")
    VKM_F(component, "Only entities with this component or behavior, such as 'Light'")
    VKM_F(place, "Only entities around this place in the world, as [x, y, z] in meters. It needs 'within'.")
    VKM_F(within, "How far from 'place' they may be, in meters")
    VKM_F(under, "Only entities below this one, by its number")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::SceneTools::ReadArguments)
    VKM_F(entities, "Their numbers, as 'find' gives them")
    VKM_F(components, "Only these components, such as 'Transform'. All when left out.")
VKM_REFLECT_END()
