#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "agent/agent_tools.h"
#include "base/reflect/reflect.h"

namespace Vkm::Engine {

struct EditorCoreContext;

/**
 * @brief The tools of an agent that build the game's code and play the game (agentTools).
 *
 * Both work through many frames. Each throws an AgentRefusal when it cannot do what was asked.
 */
namespace GameTools {

/// Have the game stand still, if there is one.
void pause(EditorCoreContext& ec);

struct BuildArguments {};

struct PlayArguments {
    std::optional<float>                    seconds;
    std::optional<std::vector<std::string>> hold;
    std::optional<glm::vec2>                mouse;
    std::optional<uint32_t>                 point;
    std::optional<bool>                     stop;
};

/**
 * @brief Compiles the game's code, and answers once the editor has loaded it, or with the errors.
 *
 * A build that takes longer than a call may goes on. The next call waits for it, and then builds what was written meanwhile.
 */
AgentAnswer build(AgentCall& call, const BuildArguments& given);

/**
 * @brief Plays the game for a time with the agent's keys and pointer in place of the person's, and pauses it.
 *
 * It answers with where the view is and what stands on the screen.
 */
AgentAnswer play(AgentCall& call, const PlayArguments& given);

} // namespace GameTools

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::GameTools::BuildArguments)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::GameTools::PlayArguments)
    VKM_F(seconds, "For how long, at most 30. One when left out, and 0 plays for one tick.")
    VKM_F(hold, "Keys and mouse buttons to hold down all that time, by name, such as ['W', 'Left Shift'] or ['Left mouse']. A short time is a tap. The input actions in the settings of the project say what they do.")
    VKM_F(mouse, "How far the mouse moves in that time, as [right, down] in pixels, to turn the view or to aim")
    VKM_F(point, "The number of a part of the game's screen to put the pointer on, as an earlier answer lists them. With 'Left mouse' in 'hold' it is clicked.")
    VKM_F(stop, "true ends the game and puts the scene back as it was before. Give it alone.")
VKM_REFLECT_END()
