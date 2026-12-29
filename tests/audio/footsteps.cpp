// A character's steps and landings, heard as the ground they fall on, or as the snow on it.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/event/event_bus.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/audio/audio_events.h"
#include "system/audio/footstep_system.h"
#include "system/physics/physics_events.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

AudioClipHandle clipNamed(ResourceManager& resources, const char* name) {
    AudioClipAsset clip;
    REQUIRE(Vkm::Audio::Clip::make(48000, 1, std::vector<int16_t>(480), clip) == "");
    return resources.add(std::move(clip), name);
}

// A character on a plank of a pier, whose rig is a child, and what the system asks to be heard.
struct Walk {
    World                       world;
    FootstepSystem              system;
    AudioClipHandle             step      = clipNamed(world.resources, "test:step");
    AudioClipHandle             land      = clipNamed(world.resources, "test:land");
    EntityId                    pier      = add();
    EntityId                    plank     = add(pier);
    EntityId                    character = add();
    EntityId                    rig       = add(character);
    std::vector<PlaySoundEvent> heard;

    Walk() {
        world.scene.add(pier, GroundSound{step, land});
        world.scene.add(character, CharacterController{});
        world.scene.add(character, Footsteps{});
        world.scene.get<Transform>(character).position = {3.0f, 1.0f, -2.0f};
        world.scene.get<CharacterController>(character).groundEntity = plank;
        system.init(world);
        world.events.subscribe<PlaySoundEvent>([this](const PlaySoundEvent& sound) {
            heard.push_back(sound);
        });
    }

    ~Walk() { system.shutdown(world); }

    Walk(const Walk& other) = delete;
    Walk& operator=(const Walk& other) = delete;

    Walk(Walk && other) = delete;
    Walk& operator=(Walk && other) = delete;

    EntityId add(EntityId parent = {}) {
        const EntityId id = world.scene.createEntity();
        world.scene.add(id, Transform{});
        if (parent) HierarchyOperations::setParent(world.scene, id, parent);
        return id;
    }

    void pass(const std::string& marker) { world.events.emit(AnimationEvent{rig, marker}); }

    // What is heard as the character does a step, and as it lands.
    AudioClipHandle stepped() {
        heard.clear();
        pass("footstep");
        return heard.empty() ? AudioClipHandle{} : heard[0].clip;
    }
    AudioClipHandle landed() {
        heard.clear();
        world.events.emit(LandingEvent{character, plank, 4.0f});
        return heard.empty() ? AudioClipHandle{} : heard[0].clip;
    }
};

} // namespace

TEST("a character's steps and landings sound like the ground, no two steps alike, and a step is softer crouched") {
    Walk walk;
    Scene& scene = walk.world.scene;
    Footsteps& steps = scene.get<Footsteps>(walk.character);
    CharacterController& controller = scene.get<CharacterController>(walk.character);
    walk.pass("footstep");
    walk.pass("footstep");
    walk.pass("swing");

    REQUIRE(walk.heard.size() == 2);
    for (const PlaySoundEvent& sound : walk.heard) {
        CHECK(sound.clip == walk.step);
        CHECK(sound.from == walk.character);
        CHECK(sound.params.position == glm::vec3(3.0f, 1.0f, -2.0f));
        CHECK_NEAR(sound.params.volume, steps.volume, steps.spread * steps.volume);
        CHECK_NEAR(sound.params.pitch, 1.0f, steps.spread);
    }
    CHECK(walk.heard[0].params.pitch != walk.heard[1].params.pitch);

    walk.heard.clear();
    const EntityId stone = walk.add();
    scene.add(stone, GroundSound{walk.land, walk.step});
    walk.world.events.emit(LandingEvent{walk.character, stone, 4.0f});
    REQUIRE(walk.heard.size() == 1);
    CHECK(walk.heard[0].clip == walk.step);
    CHECK(walk.heard[0].params.volume == steps.volume);
    CHECK(walk.heard[0].params.pitch == 1.0f);

    walk.heard.clear();
    steps.spread      = 0.0f;
    controller.stance = Stance::Crouched;
    walk.pass("footstep");
    REQUIRE(walk.heard.size() == 1);
    CHECK(walk.heard[0].params.volume == steps.crouchedVolume);
    CHECK(walk.heard[0].params.pitch == 1.0f);

    // Silent in the air, on a ground without a sound or without a clip, and without Footsteps.
    walk.heard.clear();
    const auto heardOn = [&](EntityId ground) {
        controller.groundEntity = ground;
        walk.pass("footstep");
        walk.world.events.emit(LandingEvent{walk.character, ground, 4.0f});
        return walk.heard.size();
    };
    const EntityId bare   = walk.add();
    const EntityId silent = walk.add();
    scene.add(silent, GroundSound{});
    CHECK(heardOn({}) == 0u);
    CHECK(heardOn(bare) == 0u);
    CHECK(heardOn(silent) == 0u);
    scene.remove<Footsteps>(walk.character);
    CHECK(heardOn(walk.plank) == 0u);
}

TEST("steps and landings in snow sound of it, and of the ground where a roof keeps the snow off, where too little lies and where the weather is muted") {
    Walk walk;
    Scene& scene = walk.world.scene;
    const ResourceManager& resources = walk.world.resources;
    const auto isOfSnow = [&](AudioClipHandle clip) {
        return clip != walk.step && clip != walk.land && resources.isAlive(clip) && resources.get(clip).frameCount() > 0;
    };
    float& snow = scene.state<WeatherData>().ground.snow;
    snow = 1.0f;
    walk.system.update(walk.world);
    WAIT_FOR(isOfSnow(walk.stepped()));

    // Its own body does not keep the snow off its feet.
    scene.add(walk.character, Rigidbody{});
    scene.add(walk.character, Collider{});
    scene.get<Collider>(walk.character).parts = {box({0.3f, 0.9f, 0.3f}, {0.0f, 0.9f, 0.0f})};
    const AudioClipHandle one   = walk.stepped();
    const AudioClipHandle other = walk.stepped();
    CHECK(isOfSnow(one));
    CHECK(isOfSnow(other));
    CHECK(one != other);
    CHECK(isOfSnow(walk.landed()));

    float& loudness = scene.environment().acoustics.weather;
    loudness = 0.0f;
    CHECK(walk.stepped() == walk.step);
    CHECK(walk.landed() == walk.land);
    loudness = 1.0f;
    snow     = 0.2f;
    CHECK(walk.stepped() == walk.step);
    snow = 1.0f;
    CHECK(isOfSnow(walk.stepped()));
    addBody(scene, {3.0f, 4.0f, -2.0f}, box({2.0f, 0.1f, 2.0f}), Vkm::Physics::Motion::Static);
    CHECK(walk.stepped() == walk.step);
    CHECK(walk.landed() == walk.land);
}
