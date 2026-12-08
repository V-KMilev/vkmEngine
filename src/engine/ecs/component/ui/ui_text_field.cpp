#include "ecs/component/ui/ui_text_field.h"

#include "ecs/scene.h"
#include "ecs/component/ui/ui_text.h"

namespace Vkm::Engine {

void focusField(Scene& scene, EntityId field) {
    TextFocus& focus     = scene.state<TextFocus>();
    const EntityId typed = scene.has<UITextField>(field) ? field : EntityId{};
    if (typed == focus.field) return;
    const UIText* text = scene.tryGet<UIText>(typed);
    focus = TextFocus{typed, text ? text->text.size() : 0};
}

} // namespace Vkm::Engine
