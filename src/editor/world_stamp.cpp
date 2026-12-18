#include "world_stamp.h"

#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "undo/command_stack.h"

namespace Vkm::Engine {

WorldStamp WorldStamp::of(const Scene& scene, const CommandStack& history, const ResourceManager& resources) {
    return WorldStamp{scene.epoch(), history.revision(), resources.revision()};
}

bool settled(const CommandStack& history, bool playing) {
    return !playing && history.mergeTarget() == nullptr;
}

} // namespace Vkm::Engine
