#include "system/audio/footstep_system.h"

#include <chrono>
#include <string>
#include <utility>

#include "vkm_platform/threading/thread_pool.h"

#include "core/frame/weather/weather_data.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/stance.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/audio/audio_events.h"
#include "system/physics/physics_events.h"
#include "system/weather/weather_sample.h"

namespace Vkm::Engine {

namespace {

constexpr float SNOWY = 0.5f;  ///< The share of the ground that snow covers from which on a step sounds of it.

std::vector<AudioClipAsset> readSnow() {
    std::vector<AudioClipAsset> steps;
    for (const char* name : EngineSounds::STEPS_SNOW) steps.push_back(readSound(AssetFolder::engine(), name));
    return steps;
}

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
        [this, scene = &ctx.scene, resources = &ctx.resources, events = &ctx.events](const AnimationEvent& event) {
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
            const AudioClipHandle clip = underfoot(*scene, *resources, character, at, ground->step);
            const float volume = walk->stance == Stance::Standing ? steps->volume : steps->crouchedVolume;
            PlaySoundEvent sound = soundOf(character, clip, at, volume);
            sound.vary(steps->spread);
            events->emit(sound);
        }
    );
    m_landListener = ctx.events.subscribe<LandingEvent>(
        [this, scene = &ctx.scene, resources = &ctx.resources, events = &ctx.events](const LandingEvent& landing) {
            const Footsteps* steps = scene->tryGet<Footsteps>(landing.entity);
            if (!steps) return;
            const glm::vec3 at = placeOf(*scene, landing.entity);
            const GroundSound* ground = groundSoundAt(*scene, *resources, landing.ground, at);
            if (!ground || !resources->isAlive(ground->land)) return;
            const AudioClipHandle clip = underfoot(*scene, *resources, landing.entity, at, ground->land);
            events->emit(soundOf(landing.entity, clip, at, steps->volume));
        }
    );
}

void FootstepSystem::update(FrameContext& ctx) {
    const WeatherData* weather = ctx.scene.findState<WeatherData>();
    if (m_snow.valid() || !weather || weather->ground.snow <= 0.0f) return;
    std::packaged_task<std::vector<AudioClipAsset>()> reads(&readSnow);
    m_snow = reads.get_future().share();
    Platform::addTask(std::move(reads));
}

void FootstepSystem::shutdown(FrameContext& ctx) {
    ctx.events.unsubscribe<AnimationEvent>(m_stepListener);
    ctx.events.unsubscribe<LandingEvent>(m_landListener);
}

AudioClipHandle FootstepSystem::underfoot(
    Scene& scene,
    ResourceManager& resources,
    EntityId character,
    const glm::vec3& at,
    AudioClipHandle ground
) {
    const bool read = m_snow.valid() && m_snow.wait_for(std::chrono::seconds::zero()) == std::future_status::ready;
    if (!read || scene.environment().acoustics.weather <= 0.0f) return ground;
    QueryFilter others;
    others.ignore = character;
    if (weatherAt(scene, at, others).ground.snow < SNOWY) return ground;

    const size_t next = m_steps++ % EngineSounds::STEPS_SNOW.size();
    const std::string name = engineAssetName(EngineSounds::STEPS_SNOW[next]);
    // A host that opens another project or scene drops the clip from the assets.
    const AudioClipHandle found = resources.findByName<AudioClipAsset>(name);
    return found ? found : resources.addPrivate(AudioClipAsset(m_snow.get()[next]), name);
}

} // namespace Vkm::Engine
