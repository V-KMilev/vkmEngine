#include "io/scene/rows/component_rows.h"

#include "ecs/component/animation/animation.h"
#include "ecs/component/animation/animator.h"
#include "ecs/component/animation/bone_socket.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Animation)
VKM_COMPONENT_ROW(Animator)
VKM_COMPONENT_ROW(BoneSocket)

} // namespace Vkm::Engine::ComponentSerializer
