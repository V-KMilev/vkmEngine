#pragma once

#include <cstdint>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief Places the children of an element one after another, in the order of the siblings.
 *
 * Each gets a slot as long as itself, and stands in it by its anchor, pivot and position.
 */
struct UIStack {
    /// The direction in which the children follow one another.
    enum class Axis : uint8_t {
        Vertical,    ///< From top to bottom.
        Horizontal,  ///< From left to right.
        Count
    };

    Axis  axis    = Axis::Vertical;
    float spacing = 0.0f;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::UIStack::Axis, "Vertical", "Horizontal")

VKM_REFLECT_BEGIN(::Vkm::Engine::UIStack)
    VKM_F(axis, "Vertical lays the children top to bottom, Horizontal left to right")
    VKM_F(spacing, 0.0f, 1000.0f, "Reference pixels between one child and the next")
VKM_REFLECT_END()
