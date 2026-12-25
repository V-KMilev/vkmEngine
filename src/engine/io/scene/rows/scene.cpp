#include "io/scene/rows/component_rows.h"

#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Name)
VKM_COMPONENT_ROW(Transform)
VKM_COMPONENT_ROW(Hidden)

} // namespace Vkm::Engine::ComponentSerializer
