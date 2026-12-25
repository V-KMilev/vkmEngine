#include "ecs/component/ui/ui_text.h"

#include "ecs/scene.h"

namespace Vkm::Engine {

void setText(Scene& scene, EntityId entity, std::string_view text) {
    UIText* shown = scene.tryGet<UIText>(entity);
    if (shown && shown->text != text) shown->text = text;
}

} // namespace Vkm::Engine
