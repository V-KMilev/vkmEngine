#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Makes a UIButton a tab: a click shows its page and hides the pages of the tabs beside it, those under the same parent.
 *
 * Its page showing is what makes it the chosen one, so a settings screen's tabs need no code.
 *
 * Save the screen with every page but one Hidden. The click queues its UIClickEvent as any button's does.
 */
struct UITab {
    EntityId  page{};
    glm::vec4 onColor = {0.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UITab)
    VKM_F(page, "The element a click on the tab shows, hiding the pages of the tabs beside it")
    VKM_F(onColor, "The button at rest while its page shows; clear keeps Normal Color")
VKM_REFLECT_END()
