#pragma once

#include "io/scene/scene_components.h"
#include "ui/style/editor_icons.h"

namespace Vkm::Engine {

/// The sections of the Add Component menu, in its order.
enum class AddSection {
    Behaviors,
    Render,
    Physics,
    Light,
    Audio,
    Effect,
    Animation,
    UI,
    Landscape,
    Net,
    Scene,
    Count
};

/**
 * @brief How a component is shown: the title and icon of its card, and its item in Add Component.
 *
 * One with no hint is not offered there.
 */
struct CardInfo {
    const char* title   = "";
    AddSection  section = AddSection::Scene;
    const char* hint    = nullptr;
    EditorIcon  icon    = EditorIcon::None;
};

/// Stands for a type in a function call, so that the type picks the overload.
template <typename T>
struct Tag {
    using Type = T;
};

// A component without a definition of its cardInfo does not link.
#define VKM_CARD_INFO(Type, Key) CardInfo cardInfo(Tag<Type>);
VKM_SCENE_VALUE_COMPONENTS(VKM_CARD_INFO)
#undef VKM_CARD_INFO

/**
 * @brief The value that Add Component gives a new T.
 *
 * A component that starts with other values than its defaults has an overload.
 */
template <typename T>
T addedValue(Tag<T>) {
    return T{};
}

/// A new light is a point light.
Light addedValue(Tag<Light>);

/// A new camera is not active.
Camera addedValue(Tag<Camera>);

} // namespace Vkm::Engine
