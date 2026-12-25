#include "io/scene/rows/component_rows.h"

#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/render/outline.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Mesh)
VKM_COMPONENT_ROW(LOD)
VKM_COMPONENT_ROW(Camera)
VKM_COMPONENT_ROW(FollowCamera)
VKM_COMPONENT_ROW(Outline)

} // namespace Vkm::Engine::ComponentSerializer
