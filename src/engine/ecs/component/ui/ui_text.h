#pragma once

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief Text in the rectangle of its element, on one line or more. Text that is taller goes past it, unless an element above clips it.
 */
struct UIText {
    enum class Align  : uint8_t { Left, Center, Right, Count };
    enum class VAlign : uint8_t { Top, Middle, Bottom, Count };

    static constexpr float SHADOW_DROP = 1.0f / 16.0f;  ///< How far down and to the right the shadow is, as a share of the text's height.

    std::string text;
    std::string font;
    float       pixelSize = 32.0f;
    glm::vec4   color     = {1.0f, 1.0f, 1.0f, 1.0f};
    Align       align     = Align::Left;
    VAlign      valign    = VAlign::Top;
    glm::vec4   shadow    = {0.0f, 0.0f, 0.0f, 0.0f};

    bool wrap = false;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::UIText::Align, "Left", "Center", "Right")

VKM_ENUM_NAMES(::Vkm::Engine::UIText::VAlign, "Top", "Middle", "Bottom")

VKM_REFLECT_BEGIN(::Vkm::Engine::UIText)
    VKM_F(text, "UTF-8; what the font does not cover draws nothing")
    VKM_F(font, "The font file it is drawn in; none is the engine's")
    VKM_F(pixelSize, 1.0f, 512.0f, "Text height in reference pixels")
    VKM_F(color)
    VKM_F(align, "Where each line sits across the element's rect")
    VKM_F(valign, "Where the block of lines sits in the rect, which does not bound it")
    VKM_F(shadow, "A drop shadow, so it reads over the scene; none while clear")
    VKM_F(wrap, "Breaks a line too wide for the element")
VKM_REFLECT_END()
