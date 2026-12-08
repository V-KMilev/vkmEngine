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
    return findLowestSlot<Name>(scene, [&](const Name& named) { return name == named.value; });
}

} // namespace Vkm::Engine
