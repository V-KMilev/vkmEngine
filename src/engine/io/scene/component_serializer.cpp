#include "io/scene/component_serializer.h"

#include <limits>

#include <nlohmann/json.hpp>

#include "ecs/component/scene/hierarchy.h"
#include "io/json/json_number.h"

namespace Vkm::Engine::ComponentSerializer {

nlohmann::json save(const Hierarchy& h) {
    return nlohmann::json{{"parent", h.parent().slot()}};
}
uint32_t loadParentIndex(const nlohmann::json& j) {
    return numberAt(j, "parent", std::numeric_limits<uint32_t>::max());
}

} // namespace Vkm::Engine::ComponentSerializer
