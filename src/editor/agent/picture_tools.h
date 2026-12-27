#pragma once

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "agent/agent_tools.h"
#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief The tool of an agent that shows it the scene or the game (agentTools).
 *
 * It throws an AgentRefusal when it cannot do what was asked.
 */
namespace PictureTools {

struct LookArguments {
    std::optional<uint32_t>  entity;
    std::optional<glm::vec3> from;
    std::optional<glm::vec3> at;
};

/**
 * @brief A picture of what the viewport shows, once what it shows is loaded.
 *
 * From another place, the person's view goes there for the few frames that the picture takes.
 */
AgentAnswer look(AgentCall& call, const LookArguments& given);

} // namespace PictureTools

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::PictureTools::LookArguments)
    VKM_F(entity, "Shows this entity with all below it, by its number, as large as it fits")
    VKM_F(from, "Looks from this place in the world, as [x, y, z] in meters. It needs 'at' or 'entity'.")
    VKM_F(at, "Looks at this place in the world. It needs 'from'.")
VKM_REFLECT_END()
