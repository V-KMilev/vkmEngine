#define VKM_LOG_CATEGORY "ECS"

#include "ecs/component/scene/name.h"

#include "vkm_log/logger.h"

#include "base/utf8.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

Name makeName(std::string_view text) {
    Name name;
    const size_t kept = Utf8::fittingPrefix(text, sizeof(name.value) - 1);
    text.copy(name.value, kept);
    if (kept < text.size()) {
        LOG_WARNING(
            "The name '%.*s' is longer than the %zu bytes a Name holds; cut to '%s'",
            static_cast<int>(text.size()),
            text.data(),
            sizeof(name.value) - 1,
            name.value
        );
    }
    return name;
}

EntityId findNamed(const Scene& scene, std::string_view name) {
    return findLowestSlot<Name>(scene, [&](EntityId, const Name& named) { return name == named.value; });
}

std::string described(const Scene& scene, EntityId entity) {
    if (!entity) return "a null entity";
    const std::string number = "entity " + std::to_string(entity.slot());
    if (!scene.isAlive(entity)) return number + ", which is destroyed,";
    const Name* name = scene.tryGet<Name>(entity);
    return name && name->value[0] ? "'" + std::string(name->value) + "' (" + number + ")" : number;
}

} // namespace Vkm::Engine
