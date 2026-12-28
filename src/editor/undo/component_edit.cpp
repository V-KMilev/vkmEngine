#include "undo/component_edit.h"

#include <memory>

#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "system/physics/authoring/collider_fit.h"
#include "undo/script_edit_command.h"

namespace Vkm::Engine {

std::unique_ptr<Command> valueStep(const ComponentEdit<ScriptComponent>& edit) {
    return std::make_unique<ScriptEditCommand>(edit.entity, edit.before, edit.after, edit.label);
}

void settleEdit(Rigidbody& body, const ResourceManager&) {
    Rigidbody::wake(body);
}

std::unique_ptr<Command> scaledStep(const ComponentEdit<Transform>& edit, const Collider& colliderBefore) {
    const Collider& collider = edit.scene.get<Collider>(edit.entity);
    auto step = std::make_unique<CompositeCommand>(edit.label);
    step->add(editStep(edit));
    step->add(editStep(editOf(edit, edit.entity, colliderBefore, collider)));
    return step;
}

std::unique_ptr<Command> transformStep(const ComponentEdit<Transform>& edit) {
    Collider* collider = edit.scene.tryGet<Collider>(edit.entity);
    if (!collider || edit.after.scale == edit.before.scale) return editStep(edit);
    const Collider was = *collider;
    collider->parts = rescaleParts(was.parts, edit.before.scale, edit.after.scale);
    return scaledStep(edit, was);
}

} // namespace Vkm::Engine
