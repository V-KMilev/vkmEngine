#include "io/scene/rows/component_rows.h"

#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Light)
VKM_COMPONENT_ROW(ReflectionProbe)
VKM_COMPONENT_ROW(IrradianceVolume)

} // namespace Vkm::Engine::ComponentSerializer
