#pragma once

#include <string>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Makes a UIButton show the key of an action in its UIText.
 *
 * A click rebinds it: the next key or button pressed becomes the action's, and Escape or a click elsewhere gives up (InputMap::rebindOnNextPress).
 */
struct UIKeyBinding {
    std::string action;
    float       scale  = 1.0f;
    std::string prompt = "...";
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIKeyBinding)
    VKM_F(action, "The action it shows and rebinds, such as Jump")
    VKM_F(scale, -1.0f, 1.0f, "Its key's: -1 for the one that pushes the action below zero, such as A on Move/Right")
    VKM_F(prompt, "What its text shows while it waits for the key")
VKM_REFLECT_END()
