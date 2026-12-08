#include "io/scene/rows/component_rows.h"

#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Water)
VKM_COMPONENT_ROW(Terrain)

} // namespace Vkm::Engine::ComponentSerializer
