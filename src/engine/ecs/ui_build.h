#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

} // namespace Vkm::Engine

/**
 * @brief Each function makes one finished control out of the UI components.
 *
 * docs/recipes/screens.md has examples.
 */
namespace Vkm::Engine::UI {

/// How the controls look.
struct Style {
    std::string font;                                 ///< A font file. Empty means the engine's font.
    float       textSize = 22.0f;                     ///< In reference pixels of the canvas.
    glm::vec4   text     = {1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4   button   = UIButton{}.normalColor;
    glm::vec4   hover    = UIButton{}.hoverColor;
    glm::vec4   accent   = UIButton{}.hoverColor;     ///< A slider's fill, and a toggle that is on.
    float       rounding = 6.0f;                      ///< In reference pixels.
    glm::vec4   shadow   = {0.0f, 0.0f, 0.0f, 0.0f};  ///< Behind every text. None while it is clear.
};

/// Make a canvas, drawn over those with a lower @p sortOrder.
EntityId canvas(Scene& scene, std::string_view name, int sortOrder = 0);

/// Make a rectangle of one color.
EntityId panel(Scene& scene, EntityId parent, const UIElement& at, const glm::vec4& color);

/// Make a text, aligned to the side of the parent that @p at is anchored at.
EntityId text(Scene& scene, EntityId parent, const UIElement& at, std::string words, const Style& style = {});

/// Make an element that places its children from top to bottom, @p spacing reference pixels apart.
EntityId column(Scene& scene, EntityId parent, const UIElement& at, float spacing = 0.0f);

/// Make an element that places its children from left to right, @p spacing reference pixels apart.
EntityId row(Scene& scene, EntityId parent, const UIElement& at, float spacing = 0.0f);

/**
 * @brief Make a button.
 *
 * BehaviorBase::onClick hears its clicks.
 */
EntityId button(
    Scene& scene,
    EntityId parent,
    const UIElement& at,
    std::string caption,
    const Style& style = {}
);

/**
 * @brief Make a slider.
 *
 * BehaviorBase::onChange hears the new value.
 */
EntityId slider(
    Scene& scene,
    EntityId parent,
    const UIElement& at,
    float min,
    float max,
    float value,
    const Style& style = {}
);

/**
 * @brief Make a switch.
 *
 * BehaviorBase::onChange hears 1 for on and 0 for off.
 */
EntityId toggle(Scene& scene, EntityId parent, const UIElement& at, bool on, const Style& style = {});

/**
 * @brief Make a choice that shows the option at @p index between two arrows.
 *
 * BehaviorBase::onChange hears the new index.
 */
EntityId choice(
    Scene& scene,
    EntityId parent,
    const UIElement& at,
    std::vector<std::string> options,
    int index,
    const Style& style = {}
);

/// Make a field that the player types into, holding @p words at its left, whose Enter BehaviorBase::onSubmit hears.
EntityId textField(
    Scene& scene,
    EntityId parent,
    const UIElement& at,
    std::string words,
    const Style& style = {}
);

} // namespace Vkm::Engine::UI
