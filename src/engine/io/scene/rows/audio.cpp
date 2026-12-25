#include "io/scene/rows/component_rows.h"

#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(AudioSource)
VKM_COMPONENT_ROW(AudioListener)
VKM_COMPONENT_ROW(GroundSound)
VKM_COMPONENT_ROW(Footsteps)

} // namespace Vkm::Engine::ComponentSerializer
