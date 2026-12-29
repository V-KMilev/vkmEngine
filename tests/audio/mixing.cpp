// Sound as a player hears it, pulled from the mixer without an audio device.

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "vkm_audio/acoustics.h"
#include "vkm_platform/input/input_state.h"

#include "base/event/event_bus.h"
#include "base/named_value.h"
#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/player_settings.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/project/project.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_events.h"
#include "system/audio/audio_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/player.h"
#include "harness/scratch.h"
#include "harness/world.h"

using namespace Vkm::Audio;
using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

constexpr uint32_t RATE      = 48000;
constexpr uint32_t PER_FRAME = RATE / 60;
constexpr float    WHOLE_HZ  = 4.0f * RATE / PER_FRAME;                         ///< Four periods a frame, so a frame's level is the tone's at any phase.
constexpr float    ROUNDING  = 8.0f * std::numeric_limits<float>::epsilon();  ///< A ratio of two levels as the mix and the measure round it, relative.

AudioClipHandle tone(
    ResourceManager& resources,
    float hertz,
    float seconds,
    const char* name,
    uint32_t channels = 1
) {
    std::vector<int16_t> samples(static_cast<size_t>(RATE * seconds) * channels);
    // The phase is exact, so each period of a whole number of hertz holds the same samples.
    for (size_t i = 0; i < samples.size(); ++i) {
        const double turns = std::fmod(static_cast<double>(i / channels) * hertz, RATE) / RATE;
        samples[i] = static_cast<int16_t>(16384.0 * std::sin(glm::two_pi<double>() * turns));
    }
    AudioClipAsset clip;
    REQUIRE(Clip::make(RATE, channels, std::move(samples), clip) == "");
    return resources.add(std::move(clip), name);
}

struct Ear {
    std::vector<float> left, right;  // The last frame's.

    explicit Ear(Game& game) : m_game(game) {
        REQUIRE(game.systems().audio.device().openOffline(RATE, 2));
    }

    void hear() {
        std::vector<float> both(PER_FRAME * 2);
        m_game.systems().audio.device().render(both.data(), PER_FRAME);
        left.resize(PER_FRAME);
        right.resize(PER_FRAME);
        for (uint32_t i = 0; i < PER_FRAME; ++i) {
            left[i]  = both[2 * i];
            right[i] = both[2 * i + 1];
        }
    }

    static float level(const std::vector<float>& channel) {
        double sum = 0.0;
        for (const float s : channel) sum += double(s) * s;
        return channel.empty() ? 0.0f : static_cast<float>(std::sqrt(sum / channel.size()));
    }
    float leftLevel() const  { return level(left); }
    float rightLevel() const { return level(right); }

    private:
        Game& m_game;
};

EntityId addEye(Scene& scene, const glm::vec3& at = glm::vec3(0.0f)) {
    const EntityId eye = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(eye, pose);
    scene.add(eye, Camera{});
    return eye;
}

EntityId addSource(Scene& scene, AudioClipHandle clip, const glm::vec3& at, bool spatial = true) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    AudioSource source;
    source.clip    = clip;
    source.spatial = spatial;
    scene.add(id, source);
    return id;
}

} // namespace

TEST("an AudioSource starts as the mixer's voice does, and reaches it field by field") {
    const VoiceParams authored = voiceParamsOf(AudioSource{}, glm::vec3(0.0f));
    const VoiceParams library;
    CHECK(authored.volume == library.volume);
    CHECK(authored.pitch == library.pitch);
    CHECK(authored.loop == library.loop);
    CHECK(authored.spatial == library.spatial);
    CHECK(authored.minDistance == library.minDistance);
    CHECK(authored.maxDistance == library.maxDistance);
    CHECK(authored.rolloff == library.rolloff);
    CHECK(authored.priority == library.priority);

    AudioSource source;
    source.volume      = 0.5f;
    source.pitch       = 1.5f;
    source.loop        = true;
    source.spatial     = false;
    source.minDistance = 2.0f;
    source.maxDistance = 9.0f;
    source.rolloff     = Rolloff::Inverse;
    source.priority    = 7;
    const VoiceParams params = voiceParamsOf(source, {1.0f, 2.0f, 3.0f});
    CHECK(params.volume == 0.5f);
    CHECK(params.pitch == 1.5f);
    CHECK(params.loop);
    CHECK(!params.spatial);
    CHECK(params.position == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(params.minDistance == 2.0f);
    CHECK(params.maxDistance == 9.0f);
    CHECK(params.rolloff == Rolloff::Inverse);
    CHECK(params.priority == 7);
}

TEST("a source is heard at its volume and from its place, a one-shot ends and says so, and a looping one plays on") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 0.5f, "test:tone");
    const EntityId full = addSource(scene, clip, {0.0f, 0.0f, 0.0f}, false);
    Ear ear(game);

    float loud = 0.0f, quiet = 0.0f, after = 1.0f, beside = 0.0f, beyond = 1.0f;
    bool playingAt20 = false, playingAt85 = false;
    EntityId looped;
    game.run(95, [&](int frame) {
        ear.hear();
        if (frame == 10) loud = ear.leftLevel();
        if (frame == 20) {
            playingAt20 = scene.get<AudioSource>(full).playing;
            quiet       = ear.leftLevel();
        }
        if (frame == 15) scene.get<AudioSource>(full).volume = 0.25f;
        if (frame == 45) {
            after  = ear.leftLevel();
            looped = addSource(scene, clip, {0.0f, 0.0f, -1.0f});

            AudioSource& source = scene.get<AudioSource>(looped);
            source.loop        = true;
            source.minDistance = 1.0f;
            source.maxDistance = 11.0f;
        }
        // Longer than the half-second clip, so it has looped. It then moves past its far distance.
        if (frame == 85) {
            playingAt85 = scene.get<AudioSource>(looped).playing;
            beside      = ear.leftLevel();
            scene.get<Transform>(looped).position.z = -12.0f;
        }
        if (frame == 95) beyond = ear.leftLevel();
    });

    CHECK(loud > 0.1f);
    CHECK_NEAR(quiet / loud, 0.25f, 0.25f * ROUNDING);
    CHECK(playingAt20);
    CHECK(!scene.get<AudioSource>(full).playing);
    CHECK(after < 1e-4f);
    CHECK(playingAt85);
    CHECK(beside > 0.05f);
    CHECK(beyond < 1e-4f);
}

TEST("an AudioListener is the ear when there is one, and the camera is when there is none") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene, {0.0f, 0.0f, 0.0f});
    const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 2.0f, "test:ear");
    const EntityId source = addSource(scene, clip, {-5.0f, 0.0f, 0.0f});
    scene.get<AudioSource>(source).loop = true;
    Ear ear(game);

    // On the left of the camera, and on the right of the listener, which is turned around.
    bool cameraHearsLeft = false, listenerHearsRight = false;
    float halfVolume     = 0.0f, fullVolume = 0.0f;
    game.run(40, [&](int frame) {
        ear.hear();
        if (frame == 10) {
            cameraHearsLeft = ear.leftLevel() > ear.rightLevel() * 2.0f;
            fullVolume      = ear.leftLevel();
            const EntityId listener = scene.createEntity();
            Transform turned;
            turned.rotation = glm::angleAxis(glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            scene.add(listener, turned);
            AudioListener ears;
            ears.volume = 0.5f;
            scene.add(listener, ears);
        }
        if (frame == 30) {
            listenerHearsRight = ear.rightLevel() > ear.leftLevel() * 2.0f;
            halfVolume         = ear.rightLevel();
        }
    });

    CHECK(cameraHearsLeft);
    CHECK(listenerHearsRight);
    CHECK_NEAR(halfVolume / fullVolume, 0.5f, 0.5f * ROUNDING);
}

TEST("the player's volume is over every sound, half the slider a quarter of the gain, and a listener's volume multiplies with it") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 2.0f, "test:volume");
    const EntityId source = addSource(scene, clip, {0.0f, 0.0f, 0.0f}, false);
    scene.get<AudioSource>(source).loop = true;
    Ear ear(game);

    float full = 0.0f, half = 0.0f, both = 0.0f;
    game.run(40, [&](int frame) {
        ear.hear();
        if (frame == 10) {
            full = ear.leftLevel();
            choose(game.engine().player(), [](PlayerSettings& chosen) { chosen.volume = 0.5f; });
        }
        if (frame == 20) {
            half = ear.leftLevel();
            const EntityId listener = scene.createEntity();
            scene.add(listener, Transform{});
            AudioListener ears;
            ears.volume = 0.5f;
            scene.add(listener, ears);
        }
        if (frame == 30) both = ear.leftLevel();
    });

    CHECK(full > 0.05f);
    CHECK_NEAR(half / full, 0.25f, 0.25f * ROUNDING);
    CHECK_NEAR(both / full, 0.125f, 0.125f * ROUNDING);
}

namespace {

// A project with the buses Effects and Music, Effects its default unless @p fallback names another.
void openBuses(Game& game, const std::string& fallback = "Effects") {
    Project project = game.engine().project();
    project.soundBuses      = {"Effects", "Music"};
    project.defaultSoundBus = fallback;
    game.engine().open(project);
}

void setVolume(Game& game, const std::string& bus, float volume) {
    choose(game.engine().player(), [&](PlayerSettings& chosen) { setNamed(chosen.buses, bus, volume); });
}

enum class By { Source, Event };

// The level of a tone on @p bus once the player has set @p volumes, by bus name.
float levelOn(
    By by,
    const std::string& bus,
    const std::string& fallback,
    const std::vector<std::pair<std::string, float>>& volumes
) {
    Game game;
    openBuses(game, fallback);
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 2.0f, "test:bus");
    PlaySoundEvent request     = PlaySoundEvent::at(clip, {0.0f, 0.0f, -1.0f});
    request.bus = bus;
    if (by == By::Source) {
        AudioSource& source = scene.get<AudioSource>(addSource(scene, clip, {0.0f, 0.0f, 0.0f}, false));
        source.loop = true;
        source.bus  = bus;
    }
    for (const auto& [name, volume] : volumes) setVolume(game, name, volume);
    Ear ear(game);
    float level = 0.0f;
    game.run(12, [&](int frame) {
        ear.hear();
        if (frame == 2 && by == By::Event) game.events().emit(request);
        if (frame == 10) level = ear.leftLevel();
    });
    return level;
}

} // namespace

TEST("a sound plays under its bus's volume, heard at once as the player changes it, or under the default bus's when it names none") {
    Game game;
    openBuses(game);
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 2.0f, "test:buses");
    const auto play = [&] {
        AudioSource& source = scene.get<AudioSource>(addSource(scene, clip, {0.0f, 0.0f, 0.0f}, false));
        source.loop = true;
        source.bus  = "Music";
    };
    play();
    Ear ear(game);

    // A change is heard whole in the second frame after it: the first fades to it. A source that starts on a silenced bus is silent from its first frame.
    float full = 0.0f, half = 0.0f, silenced = 0.0f;
    game.run(18, [&](int frame) {
        ear.hear();
        if (frame == 10) {
            full = ear.leftLevel();
            setVolume(game, "Music", 0.5f);
        }
        if (frame == 12) {
            half = ear.leftLevel();
            setVolume(game, "Music", 0.0f);
        }
        if (frame == 14) play();
        if (frame > 14) silenced = std::max(silenced, ear.leftLevel());
    });
    CHECK(full > 0.05f);
    CHECK_NEAR(half / full, 0.25f, 0.25f * ROUNDING);
    CHECK(silenced == 0.0f);

    struct Row {
        By          by;
        const char* bus;
        const char* fallback;
        const char* halved;
        float       share;
    };
    const Row rows[] = {
        {By::Source, "Music", "Effects", "Effects", 1.0f},
        {By::Source, "", "Effects", "Effects", 0.25f},
        {By::Source, "Effects", "", "Effects", 0.25f},
        {By::Source, "", "", "Effects", 1.0f},
        {By::Event, "Music", "Effects", "Effects", 1.0f},
        {By::Event, "Music", "Effects", "Music", 0.25f},
        {By::Event, "", "Effects", "Effects", 0.25f},
    };
    const float bySource = levelOn(By::Source, "", "", {});
    const float byEvent  = levelOn(By::Event, "", "", {});
    CHECK(byEvent > 0.05f);
    float at = 0.0f;
    for (const Row& row : rows) {
        const float whole = row.by == By::Source ? bySource : byEvent;
        const float share = levelOn(row.by, row.bus, row.fallback, {{row.halved, 0.5f}}) / whole;
        // The second part says which row failed.
        CHECK_NEAR(glm::vec2(share, at), glm::vec2(row.share, at), row.share * ROUNDING);
        at += 1.0f;
    }
}

TEST("a source on a bus the project lacks plays under the master alone, and says so once") {
    const float master = levelOn(By::Source, "", "", {});
    CHECK_NEAR(levelOn(By::Source, "Radio", "Effects", {{"Radio", 0.0f}, {"Effects", 0.5f}}) / master, 1.0f, ROUNDING);
    CHECK(countInLog("The bus 'Radio' is none of the project's soundBuses") == 1);
}

TEST("a sound asked for by event plays with no entity, and one out of reach is dropped") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const AudioClipHandle clip = tone(game.resources(), 200.0f, 1.0f, "test:shot");
    Ear ear(game);

    float heard = 0.0f, farHeard = 1.0f;
    size_t farVoices = 1;
    game.run(30, [&](int frame) {
        ear.hear();
        if (frame == 2) game.events().emit(PlaySoundEvent::at(clip, {0.0f, 0.0f, -1.0f}));
        if (frame == 10) {
            heard = ear.leftLevel();
            game.systems().audio.stopEverything();
            game.events().emit(PlaySoundEvent::at(clip, {0.0f, 0.0f, -500.0f}));
        }
        if (frame == 20) {
            farHeard  = ear.leftLevel();
            farVoices = game.systems().audio.device().voiceCount();
        }
    });

    CHECK(heard > 0.05f);
    CHECK(farHeard < 1e-4f);
    CHECK(farVoices == 0u);
}

TEST("a wall that goes away while a sound plays lets it through, in a scene with no reverb too") {
    // The levels with the wall, and well after it is gone.
    const auto hear = [](bool walled) {
        Game game;
        Scene& scene = game.scene();
        scene.environment().acoustics.reverb = 0.0f;
        addEye(scene);
        EntityId wall;
        if (walled) wall = addBody(scene, {0.0f, 0.0f, -5.0f}, box({4.0f, 4.0f, 0.2f}), Physics::Motion::Static);
        const AudioClipHandle clip = tone(game.resources(), WHOLE_HZ, 2.0f, "test:door");
        AudioSource& source = scene.get<AudioSource>(addSource(scene, clip, {0.0f, 0.0f, -10.0f}));
        source.loop        = true;
        source.maxDistance = 100.0f;
        Ear ear(game);
        float before = 0.0f, after = 0.0f;
        game.run(140, [&](int frame) {
            ear.hear();
            if (frame == 20) {
                before = ear.leftLevel();
                if (walled) scene.destroyEntity(wall);
            }
            if (frame == 140) after = ear.leftLevel();
        });
        return std::pair{before, after};
    };
    const auto open   = hear(false);
    const auto walled = hear(true);

    CHECK(walled.first < open.first * 0.9f);
    CHECK_NEAR(walled.second / open.second, 1.0f, ROUNDING);
}

TEST("the rays of the room are cast only in a scene with a reverb, and the room is forgotten once it has none") {
    World world;
    addEye(world.scene);
    addSource(world.scene, tone(world.resources, WHOLE_HZ, 1.0f, "test:tone"), {0.0f, 0.0f, -5.0f});
    DebugDraw draw;
    draw.setShown(DebugCategory::Acoustics, true);
    world.debug = &draw;
    AudioSystem audio;
    audio.setSilent();
    REQUIRE(audio.device().openOffline(RATE, 2));
    audio.init(world);
    // The lines drawn for the ear in the next frame, in the open: one for each ray.
    const auto drawn = [&](float reverb) {
        world.scene.environment().acoustics.reverb = reverb;
        audio.update(world);
        draw.collect(0.0f, world.scene.epoch());
        return draw.lines().size();
    };

    CHECK(drawn(0.0f) == Acoustics::OCCLUSION_RAYS);
    CHECK(drawn(1.0f) > Acoustics::OCCLUSION_RAYS);
    // A room that is kept would go on ringing.
    CHECK(drawn(0.0f) == Acoustics::OCCLUSION_RAYS);
    audio.shutdown(world);
}

TEST("a sound sits in the nearest body above it that a query sees, which does not block it") {
    // The speaker's own collider is on no layer, so no query sees it, and the cabinet counts as its body.
    auto hear = [](bool inCabinet) {
        Game game;
        Scene& scene = game.scene();
        addEye(scene);
        const glm::vec3 at(0.0f, 0.0f, -10.0f);
        const AudioClipHandle clip = tone(game.resources(), 6000.0f, 2.0f, "test:cabinet");
        const EntityId source = addSource(scene, clip, inCabinet ? glm::vec3(0.0f) : at);
        if (inCabinet) {
            const EntityId cabinet = addBody(scene, at, box(glm::vec3(1.0f)), Physics::Motion::Static);
            Rigidbody own;
            own.motion = Physics::Motion::Static;
            own.layer  = 0;
            scene.add(source, own);
            Collider shell;
            shell.parts = {box(glm::vec3(0.2f))};
            scene.add(source, shell);
            HierarchyOperations::setParent(scene, source, cabinet);
        }
        scene.get<AudioSource>(source).loop        = true;
        scene.get<AudioSource>(source).maxDistance = 100.0f;
        scene.environment().acoustics.reverb = 0.0f;
        Ear ear(game);
        float level = 0.0f;
        game.run(40, [&](int frame) {
            ear.hear();
            if (frame == 40) level = ear.leftLevel() + ear.rightLevel();
        });
        return level;
    };
    const float open = hear(false), inCabinet = hear(true);

    CHECK(inCabinet > open * 0.9f);
}

TEST("as many sounds play at once as the project's voiceLimit says, also once the editor changes it") {
    World world;
    world.project.voiceLimit = 3;
    world.scene.environment().acoustics.enabled = false;
    addEye(world.scene);
    const AudioClipHandle clip = tone(world.resources, WHOLE_HZ, 0.5f, "test:tone");
    // Sounds that play once, as a loop that finds no place waits for one and keeps its voice.
    for (int i = 0; i < 5; ++i) {
        world.scene.get<AudioSource>(addSource(world.scene, clip, glm::vec3(0.0f), false)).playing = true;
    }
    AudioSystem audio;
    audio.setSilent();
    REQUIRE(audio.device().openOffline(RATE, 2));
    audio.init(world);
    audio.update(world);
    CHECK(audio.device().voiceCount() == 3u);

    world.project.voiceLimit = 2;
    audio.update(world);
    CHECK(audio.device().voiceCount() == 2u);
    audio.shutdown(world);
}

TEST("a source to play on start starts once the world plays, also while the game's time stands or a step runs, and never while the host pauses or the world waits") {
    World world;
    world.scene.environment().acoustics.enabled = false;
    addEye(world.scene);
    const AudioClipHandle clip = tone(world.resources, WHOLE_HZ, 0.5f, "test:tone");
    AudioSystem audio;
    audio.setSilent();
    REQUIRE(audio.device().openOffline(RATE, 2));
    audio.init(world);
    Clock& clock = world.clock;
    // A new source under each state of the clock, after a frame of it.
    const auto startsUnder = [&](const std::function<void()>& state) {
        clock.setPaused(false);
        clock.setGamePaused(false);
        clock.setMenuShown(false);
        clock.setTimeScale(1.0f);
        clock.setWorldWaiting(false);
        clock.beginFrame();
        state();
        const EntityId id = addSource(world.scene, clip, glm::vec3(0.0f), false);
        audio.update(world);
        const AudioSource& source = world.scene.get<AudioSource>(id);
        return source.started && source.playing;
    };

    CHECK(startsUnder([&] { clock.setGamePaused(true); }));
    CHECK(startsUnder([&] { clock.setMenuShown(true); }));
    CHECK(startsUnder([&] { clock.setTimeScale(0.0f); }));
    // As the editor's Step runs one tick of a paused world.
    bool stepped = false;
    CHECK(startsUnder([&] {
        clock.setPaused(true);
        clock.requestStep(1);
        clock.beginFrame();
        stepped = clock.consumeFixedStep();
    }));
    CHECK(stepped);
    CHECK(!startsUnder([&] { clock.setPaused(true); }));
    CHECK(!startsUnder([&] { clock.setWorldWaiting(true); }));
    audio.shutdown(world);
}

TEST("a world played alone is first heard as it is first seen, with what it asked for before") {
    World world;
    world.scene.environment().acoustics.enabled = false;
    addEye(world.scene);
    const AudioClipHandle clip = tone(world.resources, WHOLE_HZ, 0.5f, "test:tone");
    AudioSystem audio;
    audio.setSilent();
    REQUIRE(audio.device().openOffline(RATE, 2));
    audio.init(world);

    // Behind the splash: the frame that its loading waits for, then one that it stands still in.
    world.sceneChange.setSplashCovers(true);
    addSource(world.scene, clip, glm::vec3(0.0f), false);
    for (const bool waits : {false, true}) {
        world.clock.setWorldWaiting(waits);
        world.events.emit(PlaySoundEvent::flat(clip));
        audio.update(world);
        CHECK(audio.device().voiceCount() == 0u);
    }

    world.clock.setWorldWaiting(false);
    world.sceneChange.setSplashCovers(false);
    audio.update(world);
    // The source and the first frame's sound. One that a standing world asks for in every frame would be heard as many times at once.
    CHECK(audio.device().voiceCount() == 2u);
    audio.shutdown(world);
}

TEST("a looping source that loses its place to louder sounds stays playing, and is heard again once they end") {
    Game game;
    Project project = game.engine().project();
    project.voiceLimit = 1;
    game.engine().open(project);
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const EntityId rain = addSource(scene, tone(game.resources(), WHOLE_HZ, 2.0f, "test:rain"), glm::vec3(0.0f), false);
    scene.get<AudioSource>(rain).loop   = true;
    scene.get<AudioSource>(rain).volume = 0.25f;
    const AudioClipHandle shot = tone(game.resources(), WHOLE_HZ, 0.25f, "test:shot");
    Ear ear(game);

    // The shot lasts 15 frames.
    float alone = 0.0f, during = 1.0f, after = 0.0f;
    bool playingDuring = false;
    game.run(40, [&](int frame) {
        ear.hear();
        if (frame == 10) {
            alone = ear.leftLevel();
            addSource(scene, shot, glm::vec3(0.0f), false);
        }
        if (frame == 16) {
            during        = ear.leftLevel();
            playingDuring = scene.get<AudioSource>(rain).playing;
        }
        if (frame == 40) after = ear.leftLevel();
    });

    CHECK(alone > 0.01f);
    CHECK_NEAR(during / alone, 4.0f, 4.0f * ROUNDING);
    CHECK(playingDuring);
    CHECK(scene.get<AudioSource>(rain).playing);
    CHECK_NEAR(after / alone, 1.0f, ROUNDING);
}

TEST("a hidden source is silent: one to play on start waits until it is shown, and one playing stops until then") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    addEye(scene);
    const EntityId hum = addSource(
        scene,
        tone(game.resources(), 220.0f, 1.0f, "test:hum"),
        {0.0f, 0.0f, 0.0f},
        false
    );
    scene.get<AudioSource>(hum).loop = true;
    const EntityId lamp = scene.createEntity();
    scene.add(lamp, Transform{});
    HierarchyOperations::setParent(scene, hum, lamp);
    scene.add(lamp, Hidden{});
    Ear ear(game);

    // Shown after frame 10 and hidden again after frame 25.
    std::vector<float> heard;
    bool startedHidden = true;
    game.run(40, [&](int frame) {
        ear.hear();
        heard.push_back(ear.leftLevel());
        if (frame == 10) {
            startedHidden = scene.get<AudioSource>(hum).started;
            scene.remove<Hidden>(lamp);
        }
        if (frame == 25) scene.add(lamp, Hidden{});
    });

    CHECK(*std::max_element(heard.begin(), heard.begin() + 10) < 1e-4f);
    CHECK(!startedHidden);
    CHECK(heard[19] > 0.1f);
    CHECK(heard[39] < 1e-4f);
    CHECK(scene.get<AudioSource>(hum).playing);
}

TEST("with no device the engine runs silent, and a one-shot still ends") {
    Game game;
    Scene& scene = game.scene();
    addEye(scene);
    const EntityId source = addSource(
        scene,
        tone(game.resources(), 200.0f, 0.1f, "test:silent"),
        {0.0f, 0.0f, 0.0f}
    );

    game.run(30);

    CHECK(!game.systems().audio.device().isOpen());
    CHECK(!scene.get<AudioSource>(source).playing);
    CHECK(scene.get<AudioSource>(source).started);
}
