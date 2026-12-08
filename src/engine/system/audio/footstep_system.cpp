#include "system/audio/footstep_system.h"

#include <glm/glm.hpp>

#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/stance.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/audio/audio_events.h"
#include "system/physics/physics_events.h"

namespace Vkm::Engine {

namespace {

glm::vec3 placeOf(const Scene& scene, EntityId id) {
    return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, id)[3]);
}

PlaySoundEvent soundOf(EntityId character, AudioClipHandle clip, const glm::vec3& at, float volume) {
    PlaySoundEvent sound = PlaySoundEvent::at(clip, at, volume);
    sound.from = character;
    return sound;
}

} // namespace

void FootstepSystem::init(FrameContext& ctx) {
    m_stepListener = ctx.events.subscribe<AnimationEvent>(
        [scene = &ctx.scene, resources = &ctx.resources, events = &ctx.events](const AnimationEvent& event) {
            if (event.marker != Footsteps::MARKER) return;
            // The rig may stand below the character.
            const EntityId character =
                HierarchyOperations::findInSelfOrAncestors<Footsteps>(*scene, event.entity);
            const Footsteps* steps = scene->tryGet<Footsteps>(character);
            const CharacterController* walk = scene->tryGet<CharacterController>(character);
            if (!steps || !walk) return;
            const glm::vec3 at = placeOf(*scene, character);
            const GroundSound* ground = groundSoundAt(*scene, *resources, walk->groundEntity, at);
            if (!ground || !resources->isAlive(ground->step)) return;
            const float volume   = walk->stance == Stance::Standing ? steps->volume : steps->crouchedVolume;
            PlaySoundEvent sound = soundOf(character, ground->step, at, volume);
            sound.vary(steps->spread);
            events->emit(sound);
        }
    );
    m_landListener = ctx.events.subscribe<LandingEvent>(
        [scene = &ctx.scene, resources = &ctx.resources, events = &ctx.events](const LandingEvent& landing) {
            const Footsteps* steps = scene->tryGet<Footsteps>(landing.entity);
            if (!steps) return;
            const glm::vec3 at = placeOf(*scene, landing.entity);
            const GroundSound* ground = groundSoundAt(*scene, *resources, landing.ground, at);
            if (!ground || !resources->isAlive(ground->land)) return;
            events->emit(soundOf(landing.entity, ground->land, at, steps->volume));
        }
    );
}

void FootstepSystem::shutdown(FrameContext& ctx) {
    ctx.events.unsubscribe<AnimationEvent>(m_stepListener);
    ctx.events.unsubscribe<LandingEvent>(m_landListener);
}

} // namespace Vkm::Engine
