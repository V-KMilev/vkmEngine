#include "io/scene/rows/component_rows.h"

#include "ecs/component/physics/buoyancy.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/character_eye.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(Rigidbody)
VKM_COMPONENT_ROW(Collider)
VKM_COMPONENT_ROW(CharacterController)
VKM_COMPONENT_ROW(CharacterEye)
VKM_COMPONENT_ROW(Buoyancy)
VKM_COMPONENT_ROW(Joint)
VKM_COMPONENT_ROW(Ragdoll)

} // namespace Vkm::Engine::ComponentSerializer
