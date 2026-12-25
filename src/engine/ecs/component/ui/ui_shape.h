#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief How a filled rectangle looks besides its color: its corners, its border and a gradient.
 */
struct UIShape {
    float     cornerRadius = 0.0f;
    float     borderWidth  = 0.0f;
    glm::vec4 borderColor  = {1.0f, 1.0f, 1.0f, 1.0f};
    bool      gradient     = false;
    glm::vec4 bottomColor  = {1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIShape)
    VKM_F(cornerRadius, 0.0f, 4096.0f, "Corner rounding in reference pixels")
    VKM_F(borderWidth, 0.0f, 512.0f, "An edge drawn inside the rect; 0 is none")
    VKM_F(borderColor)
    VKM_F(gradient, "Fades the fill to Bottom Color at the bottom edge")
    VKM_F(bottomColor, "The fill at the bottom edge, while Gradient is on")
VKM_REFLECT_END()
