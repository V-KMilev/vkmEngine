#pragma once

#include <string>
#include <vector>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Lets the player choose one of several options with two UIButtons.
 *
 * A click moves `index` by one, stops at either end, and queues a UIValueEvent with the new index.
 */
struct UIChoice {
    std::vector<std::string> options;
    int                      index = 0;

    EntityId back{};
    EntityId next{};
    EntityId text{};
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIChoice)
    VKM_F(options, "What its text shows, one a line, in step order")
    VKM_F(index, "Stepped by the arrows; write it to set it; out of range shows nothing")
    VKM_F(back, "The UI Button stepping toward the first option")
    VKM_F(next, "The UI Button stepping toward the last")
    VKM_F(text, "Its UI Text shows the option: best a child; none for no text")
VKM_REFLECT_END()
