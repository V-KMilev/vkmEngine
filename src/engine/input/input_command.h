#pragma once

#include <array>
#include <cstdint>

#include <glm/gtc/quaternion.hpp>

namespace Vkm::Engine {

inline constexpr uint32_t MAX_INPUT_ACTIONS = 32;  ///< The most actions that one command carries.

inline constexpr uint32_t MAX_COMMAND_PAYLOAD = 16;  ///< The most bytes of its own that a game can put in a command.

/**
 * @brief All the input of one simulation tick: the axes as they are then, and every press and release since the previous command.
 */
struct InputCommand {
    uint32_t tick = 0;  ///< The simulation tick that the command drives, counted by each end on its own, so no seed that both must share. A replay runs old ticks under their own numbers.

    std::array<float, MAX_INPUT_ACTIONS> axis{};  ///< -1..1, indexed by InputMap::indexOf.

    uint32_t pressed  = 0;  ///< One bit for each action that became active since the last command.
    uint32_t released = 0;  ///< One bit for each action that stopped being active since the last command.

    static_assert(
        MAX_INPUT_ACTIONS <= 32,
        "pressed / released carry one bit per action in a uint32_t, "
        "so an action past bit 31 has nowhere to be recorded"
    );

    glm::quat view{1.0f, 0.0f, 0.0f, 0.0f};  ///< Where the player looked when this input was taken.

    std::array<uint8_t, MAX_COMMAND_PAYLOAD> payload{};  ///< The game's own bytes, payloadSize of them in use (docs/input.md, "On the tick").
    uint8_t                                  payloadSize = 0;

    /**
     * @brief Take out what the player did in this tick, as if it was nothing.
     *
     * The tick stays, and where the player looked.
     */
    void clearInput() {
        axis.fill(0.0f);
        pressed     = 0;
        released    = 0;
        payloadSize = 0;
    }
};

} // namespace Vkm::Engine
