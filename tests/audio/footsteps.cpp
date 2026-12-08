// A character's steps and landings, heard as the ground they fall on.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/event/event_bus.h"
#include "ecs/component/audio/footsteps.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_events.h"
#include "system/audio/audio_events.h"
#include "system/audio/footstep_system.h"
#include "system/physics/physics_events.h"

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
};

} // namespace

TEST("a character's step plays the sound of what it stands on, or of what that hangs from, at its place, no two alike, and softer crouched") {
    Walk walk;
    Footsteps& steps = walk.world.scene.get<Footsteps>(walk.character);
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
    steps.spread = 0.0f;
    walk.world.scene.get<CharacterController>(walk.character).stance = Stance::Crouched;
    walk.pass("footstep");
    REQUIRE(walk.heard.size() == 1);
    CHECK(walk.heard[0].params.volume == steps.crouchedVolume);
    CHECK(walk.heard[0].params.pitch == 1.0f);
}

TEST("a landing plays the landing of the ground it says, at the character's own loudness") {
    Walk walk;
    const EntityId stone = walk.add();
    walk.world.scene.add(stone, GroundSound{walk.land, walk.step});

    walk.world.events.emit(LandingEvent{walk.character, stone, 4.0f});

    REQUIRE(walk.heard.size() == 1);
    CHECK(walk.heard[0].clip == walk.step);
    CHECK(walk.heard[0].params.volume == walk.world.scene.get<Footsteps>(walk.character).volume);
    CHECK(walk.heard[0].params.pitch == 1.0f);
}

TEST("a step is silent in the air, on a ground without a sound or a clip, and for a character without Footsteps") {
    Walk walk;
    Scene& scene = walk.world.scene;
    CharacterController& controller = scene.get<CharacterController>(walk.character);

    controller.groundEntity = {};
    walk.pass("footstep");
    const EntityId bare = walk.add();
    controller.groundEntity = bare;
    walk.pass("footstep");
    walk.world.events.emit(LandingEvent{walk.character, bare, 4.0f});
    scene.add(bare, GroundSound{});
    walk.pass("footstep");
    walk.world.events.emit(LandingEvent{walk.character, bare, 4.0f});
    controller.groundEntity = walk.plank;
    scene.remove<Footsteps>(walk.character);
    walk.pass("footstep");
    walk.world.events.emit(LandingEvent{walk.character, walk.plank, 4.0f});

    CHECK(walk.heard.empty());
}
