#pragma once

#include <string>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Words about its element, which another element's UIText shows while the pointer is over it or anything below it: a line at the foot of a settings screen that says what the row under the pointer does.
 *
 * The pointer is over what blocks it, so a row that a hint describes needs a UIImage or a UIButton that blocks. While the pointer is over no element whose hint names a line, that line is empty.
 */
struct UIHint {
    std::string text;
    EntityId    line{};
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIHint)
    VKM_F(text, "What its element does, in a few words")
    VKM_F(line, "The UI Text that shows them while the pointer is over the element or anything below it")
VKM_REFLECT_END()
