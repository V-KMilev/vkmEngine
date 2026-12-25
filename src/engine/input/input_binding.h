#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "vkm_platform/input/key.h"

namespace Vkm::Engine {

/**
 * @brief The physical control that gives an action its value: a key or a mouse button.
 */
using InputControl = std::variant<Platform::Key, Platform::MouseButton>;

/**
 * @brief One physical control of an action.
 */
struct InputBinding {
    InputControl control = Platform::Key::Space;
    float        scale   = 1.0f;  ///< What the control adds to axis(). The sign gives the direction.

    /// Make the binding of a keyboard key.
    static InputBinding key(Platform::Key pressed, float scale = 1.0f) { return {pressed, scale}; }

    /// Make the binding of a mouse button.
    static InputBinding mouse(Platform::MouseButton button, float scale = 1.0f) { return {button, scale}; }

    /// Whether this binding is @p key, at any scale.
    bool is(Platform::Key key) const { return control == InputControl(key); }

    /// Whether this binding is @p button, at any scale.
    bool is(Platform::MouseButton button) const { return control == InputControl(button); }

    bool operator==(const InputBinding& other) const { return control == other.control && scale == other.scale; }
};

/**
 * @brief One action of a game, with its controls until the player chooses others.
 *
 * It is an entry of project.json's `actions`.
 */
struct InputAction {
    std::string               name;      ///< For example "Move/Forward". Saved bindings name the action by it.
    std::vector<InputBinding> bindings;

    bool operator==(const InputAction& other) const { return name == other.name && bindings == other.bindings; }
};

/**
 * @brief The name of a binding, for a controls screen and for project.json: "W", "Left Shift", "Left mouse".
 *
 * A key has the English name that a US layout prints at its place.
 *
 * @param binding The key or button.
 * @return Its name.
 */
std::string bindingName(const InputBinding& binding);

/**
 * @brief Find the key or the button with a given name.
 *
 * @param name As bindingName() writes it.
 * @return The binding with scale 1, or none when no control has that name.
 */
std::optional<InputBinding> bindingNamed(std::string_view name);

} // namespace Vkm::Engine
