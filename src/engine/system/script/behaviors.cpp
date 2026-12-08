#include "system/script/behaviors.h"

#include <memory>

namespace Vkm::Engine {

// Here because they need the whole BehaviorBase, which the component's header only declares.
ScriptComponent::ScriptComponent() = default;
ScriptComponent::~ScriptComponent() = default;

ScriptComponent::ScriptComponent(const ScriptComponent& other)
    : unknown(other.unknown)
{
    behaviors.reserve(other.behaviors.size());
    for (const std::unique_ptr<BehaviorBase>& behavior : other.behaviors) {
        behaviors.push_back(behavior->clone());
    }
}

ScriptComponent& ScriptComponent::operator=(const ScriptComponent& other) {
    if (this != &other) *this = ScriptComponent(other);
    return *this;
}

ScriptComponent::ScriptComponent(ScriptComponent && other) noexcept = default;
ScriptComponent& ScriptComponent::operator=(ScriptComponent && other) noexcept = default;

} // namespace Vkm::Engine
