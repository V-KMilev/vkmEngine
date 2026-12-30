#define VKM_LOG_CATEGORY "AUDIO"

#include "system/audio/audio_system.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/hidden_set.h"
#include "core/frame/weather/weather_data.h"
#include "core/player_settings.h"
#include "base/event/event_bus.h"
#include "base/math/rotation.h"
#include "debug/draw/debug_draw.h"
#include "base/profiler.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/settings/environment.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "net/net_session.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

static_assert(Config::DEFAULT_VOICE_LIMIT == Audio::DEFAULT_VOICE_LIMIT, "a project that names no voice limit gets the device's own");

namespace {

QueryFilter acousticRayFilter() {
    QueryFilter filter;
    filter.hitDynamic = false;
    return filter;
}

bool shaped(const AudioSource& source) { return source.spatial && source.acoustics; }

bool sounding(const AudioSource& source) { return source.playing || (source.playOnStart && !source.started); }

constexpr float LEAST_SPREAD = 0.25f;  ///< In meters. Sound bends around what is thinner than its wavelength, 0.34 m at 1 kHz, so a post does not hide a voice.
constexpr float MOST_SPREAD  = 1.0f;   ///< In meters, a doorway's width: a wide source heard through a door is not heard past the wall beside it.

// The side rays aim at half the emitter's size.
float spreadAround(float minDistance) { return std::clamp(minDistance * 0.5f, LEAST_SPREAD, MOST_SPREAD); }

constexpr float BOUNCE_KEEPS = 0.6f;  ///< The share of its color that a room ray keeps at each bounce.

constexpr float ESCAPE_DRAWN = 2.0f;  ///< How far, in meters, a room ray that hits nothing more is drawn on.
constexpr float ESCAPE_SHARE = 0.5f;  ///< The share of its color on that last leg.

constexpr float BEYOND_SHARE = 0.3f;  ///< The share of its color that a blocked ray keeps past the point that blocked it.

// The volume squared, so that the middle of a slider sounds about half as loud.
float gainOf(float volume) { return volume * volume; }

// The device's bus of the project's bus at @p place. Bus 0 holds the sounds under the master alone, so its gain is never set.
Audio::BusId deviceBus(size_t place) { return static_cast<Audio::BusId>(place + 1); }

struct GatheredRays {
    const QueryParts& world;
    EntityId          ignore{};

    bool operator()(
        glm::vec3 origin,
        glm::vec3 direction,
        float reach,
        Audio::Acoustics::Strike& strike
    ) const {
        const std::optional<RayHit> hit = world.raycast(origin, direction, reach, ignore);
        if (!hit) return false;
        strike = {hit->distance, hit->point, hit->normal};
        return true;
    }
};

constexpr int      SKY_RAYS       = 24;                 ///< From the ear, spread evenly over the half sphere above it.
constexpr float    OUTDOORS_HIDES = 0.6f;               ///< The share of the sky that may be hidden before the weather sounds duller.
constexpr float    GOLDEN_TURN    = 0.618034f;          ///< Of a circle, from one ray to the next, so that no two lie above each other.
constexpr float    ROOM_HIGH      = 3.0f;               ///< In meters. The rain on a roof no higher over the ear than this is heard whole, as in a room right under it.
constexpr uint64_t WEATHER_TURN   = uint64_t{1} << 32;  ///< The weather's key for Ear::asksOcclusion(), past every entity's slot.

float coveredSky(const GatheredRays& rays, const glm::vec3& ear) {
    int hidden = 0;
    for (int i = 0; i < SKY_RAYS; ++i) {
        const float up   = (static_cast<float>(i) + 0.5f) / static_cast<float>(SKY_RAYS);
        const float turn = static_cast<float>(i) * glm::two_pi<float>() * GOLDEN_TURN;
        const float out  = std::sqrt(1.0f - up * up);
        Audio::Acoustics::Strike strike;
        hidden += rays(ear, {out * std::cos(turn), up, out * std::sin(turn)}, Audio::Acoustics::ROOM_REACH, strike);
    }
    return static_cast<float>(hidden) / static_cast<float>(SKY_RAYS);
}

// How close over the ear the roof is that the rain falls on: 0 for none, 1 for a room's. The ray comes from above, as the rain does, so a ceiling with more floors over it is no roof.
float roofOver(const GatheredRays& rays, const glm::vec3& ear) {
    constexpr float HIGH = Audio::Acoustics::ROOM_REACH;
    Audio::Acoustics::Strike strike;
    if (!rays(ear + glm::vec3(0.0f, HIGH, 0.0f), {0.0f, -1.0f, 0.0f}, HIGH, strike)) return 0.0f;
    return ROOM_HIGH / std::max(HIGH - strike.distance, ROOM_HIGH);
}

EntityId bodyOf(const Scene& scene, EntityId id) {
    EntityId found{};
    HierarchyOperations::forSelfAndAncestors(scene, id, [&](EntityId at) {
        const Collider*  collider = scene.tryGet<Collider>(at);
        const Rigidbody* body     = scene.tryGet<Rigidbody>(at);
        if (collider && body && acousticRayFilter().sees(*body, *collider)) found = at;
        return !found;
    });
    return found;
}

glm::vec3 heardAt(const Scene& scene, EntityId id) {
    const Transform* at = scene.tryGet<Transform>(id);
    return at ? resolvedWorldPosition(scene, id, *at) : glm::vec3(0.0f);
}

Math::AABB acousticBounds(Scene& scene, const HiddenSet* hidden, const glm::vec3& ear) {
    const glm::vec3 reach(Audio::Acoustics::ROOM_REACH);
    Math::AABB around{ear - reach, ear + reach};
    scene.forEach<AudioSource>([&](EntityId id, const AudioSource& source) {
        const bool heard = sounding(source) && shaped(source) && !isHidden(hidden, id);
        if (heard) around.expand(heardAt(scene, id));
    });
    return around;
}

} // namespace

void AudioSystem::init(FrameContext& ctx) {
    // With 0, the first frame would look as if the world had been replaced.
    m_worldEpoch = ctx.scene.epoch();

    // Returns at once, as the device opens off the frame. Without one, update() tries again.
    if (!m_silent) m_device.open();

    // Only kept here, because emit() may come while another system goes through its components.
    m_playListener = ctx.events.subscribe<PlaySoundEvent>(
        [this, &ctx](const PlaySoundEvent& request) {
            // All that a world asks while it stands still unseen, as from an onRealtimeUpdate, would be heard at once as it is seen.
            const bool stands = ctx.sceneChange.unseen() && ctx.clock.isWorldWaiting();
            if (!ctx.net.isReplaying() && !stands) m_pending.push_back({request, ctx.scene.epoch()});
        }
    );
}

void AudioSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("AudioSystem");

    if (ctx.scene.epoch() != m_worldEpoch) {
        m_worldEpoch = ctx.scene.epoch();
        endWorld();
    }

    // A world played alone is heard as it is first seen, with what it asked for before (docs/core/frame.md, "The fixed step").
    const bool unheard = ctx.sceneChange.unseen() && ctx.net.isOffline();
    // An emit() during the update could add to the first list.
    m_starting.clear();
    if (!unheard) m_starting.swap(m_pending);

    // Also as the editor changes the project while the device plays.
    if (m_voiceLimit != ctx.project.voiceLimit) {
        m_voiceLimit = ctx.project.voiceLimit;
        m_device.setVoiceLimit(*m_voiceLimit);
    }
    m_device.update();

    updateListener(ctx);
    // A sound that plays already follows its bus's volume too.
    const std::vector<std::string>& buses = ctx.project.soundBuses;
    for (size_t place = 0; place < buses.size(); ++place) {
        m_device.setBusGain(deviceBus(place), gainOf(ctx.player.busVolume(ctx.project, buses[place])));
    }
    Listen listen = updateAcoustics(ctx);

    ++m_frame;
    // Not held by the game's own pause, as no sound is (docs/audio/using.md, "Pause").
    const bool worldPlayed = ctx.clock.isWorldPlayed();

    // A source without a Transform too, or a 2D one would stay silent.
    Scene& scene = ctx.scene;
    scene.forEach<AudioSource>([&](EntityId id, AudioSource& source) {
        // A spent one-shot stays on its entity, so a source with nothing to play is passed by.
        if (unheard || !sounding(source) || isHidden(ctx.hidden, id)) return;
        if (source.playOnStart && !source.started && worldPlayed) {
            source.started = true;
            source.playing = true;
        }
        reconcileSource(ctx, listen, Heard{id, source, heardAt(scene, id), listen.on && shaped(source)});
    });

    // Not visited: silent, hidden, or the AudioSource or its entity is gone.
    for (auto it = m_voices.begin(); it != m_voices.end(); ) {
        if (it->second.seenOnFrame == m_frame) {
            ++it;
            continue;
        }
        m_device.stopVoice(it->second.voice);
        it = m_voices.erase(it);
    }

    startPendingRequests(ctx, listen);
    playWeather(ctx, listen);
    drawAcoustics(ctx, listen);
}

void AudioSystem::drawAcoustics(FrameContext& ctx, Listen& listen) {
    if (!ctx.debug || !listen.on || !ctx.debug->shown(DebugCategory::Acoustics)) return;
    DebugDraw& draw = *ctx.debug;
    const auto drawn = [](DebugPalette::Color shade) {
        return DebugStyle(shade).in(DebugCategory::Acoustics);
    };
    const DebugPalette::Color color = DebugPalette::of(DebugCategory::Acoustics);

    // From where the ear was when each ray was cast.
    for (const Audio::Acoustics::RoomRay& ray : m_ear.rays()) {
        float share = 1.0f;
        for (size_t leg = 0; leg < static_cast<size_t>(ray.strikes); ++leg) {
            const DebugStyle style = drawn(color.faded(share));
            draw.line(ray.path[leg], ray.path[leg + 1], style);
            draw.point(ray.path[leg + 1], style);
            share *= BOUNCE_KEEPS;
        }
        if (ray.escape != glm::vec3(0.0f)) {
            const glm::vec3& from = ray.path[static_cast<size_t>(ray.strikes)];
            draw.line(from, from + ray.escape * ESCAPE_DRAWN, drawn(color.faded(share * ESCAPE_SHARE)));
        }
    }

    const DebugStyle clear   = drawn(color);
    const DebugStyle blocked = drawn(DebugPalette::OCCLUDED);
    const DebugStyle beyond  = drawn(DebugPalette::OCCLUDED.faded(BEYOND_SHARE));
    Scene& scene = ctx.scene;
    for (const auto& [slot, active] : m_voices) {
        const AudioSource* source = scene.tryGet<AudioSource>(active.entity);
        const Transform* at = scene.tryGet<Transform>(active.entity);
        if (!source || !at || !shaped(*source)) continue;
        const GatheredRays rays{world(ctx, listen), bodyOf(scene, active.entity)};
        const glm::vec3 position = resolvedWorldPosition(scene, active.entity, *at);
        const float radius = spreadAround(source->minDistance);
        const auto aimed = Audio::Acoustics::castOcclusionRays(rays, m_listenerPosition, position, radius);
        for (const Audio::Acoustics::OcclusionRay& ray : aimed) {
            if (!ray.cast) continue;
            if (!ray.blocked) {
                draw.line(m_listenerPosition, ray.target, clear);
                continue;
            }
            draw.line(m_listenerPosition, ray.strike.point, blocked);
            draw.point(ray.strike.point, blocked);
            draw.line(ray.strike.point, ray.target, beyond);
        }
    }
}

void AudioSystem::shutdown(FrameContext& ctx) {
    ctx.events.unsubscribe<PlaySoundEvent>(m_playListener);
    m_playListener = 0;
    stopEverything();
    m_device.close();
}

Audio::VoiceId AudioSystem::voiceOf(EntityId entity) const {
    const auto it = m_voices.find(entity.slot());
    if (it == m_voices.end() || it->second.entity != entity) return 0;
    return it->second.voice;
}

void AudioSystem::updateListener(FrameContext& ctx) {
    Scene& scene = ctx.scene;

    const EntityId listener = findActiveListener(scene);
    const EntityId entity   = listener ? listener : ctx.camera.of(scene);
    const float volume = (listener ? scene.get<AudioListener>(listener).volume : 1.0f) * gainOf(ctx.player.settings().volume);
    m_device.setMasterGain(volume);

    m_hasListener = static_cast<bool>(entity);
    if (!m_hasListener) {
        m_device.listen(std::nullopt);
        return;
    }

    const Transform& pose     = scene.get<Transform>(entity);
    const glm::quat  rotation = resolvedWorldRotation(scene, entity, pose);
    m_listenerPosition = resolvedWorldPosition(scene, entity, pose);
    m_device.listen(Audio::Listener{m_listenerPosition, Math::computeForward(rotation), Math::computeUp(rotation)});
}

AudioSystem::Listen AudioSystem::updateAcoustics(FrameContext& ctx) {
    Scene& scene = ctx.scene;
    const AcousticsSettings& settings = scene.environment().acoustics;
    Listen listen;
    listen.on    = settings.enabled && m_hasListener && m_device.isOpen();
    listen.rings = listen.on && settings.reverb > 0.0f;

    if (!listen.rings) m_ear.forget();

    const auto cast    = [&] { return GatheredRays{world(ctx, listen)}; };
    const bool hearing = listen.rings && hearsShaped(scene, ctx.hidden);
    m_ear.update(ctx.clock.deltaTime(), hearing, m_listenerPosition, settings.reverb, cast);

    const Audio::Acoustics::Reverb& reverb = m_ear.reverb();
    m_device.setRoomReverb(reverb.decaySeconds, reverb.wet);
    return listen;
}

bool AudioSystem::hearsShaped(Scene& scene, const HiddenSet* hidden) const {
    for (const Asked& asked : m_starting) {
        if (asked.request.params.spatial && asked.request.acoustics) return true;
    }
    bool heard = false;
    scene.forEach<AudioSource>([&](EntityId id, const AudioSource& source) {
        heard = heard || (sounding(source) && shaped(source) && !isHidden(hidden, id));
    });
    return heard;
}

const QueryParts& AudioSystem::world(FrameContext& ctx, Listen& listen) {
    if (listen.gathered) return m_world;
    Math::AABB around = acousticBounds(ctx.scene, ctx.hidden, m_listenerPosition);
    for (const Asked& asked : m_starting) {
        const PlaySoundEvent& request = asked.request;
        if (request.params.spatial && request.acoustics) around.expand(request.params.position);
    }
    m_world.gather(ctx.scene, acousticRayFilter(), around);
    listen.gathered = true;
    return m_world;
}

float AudioSystem::blockedShare(
    FrameContext& ctx,
    Listen& listen,
    const glm::vec3& position,
    float minDistance,
    EntityId body
) {
    const GatheredRays rays{world(ctx, listen), body};
    return Audio::Acoustics::blockedShare(rays, m_listenerPosition, position, spreadAround(minDistance));
}

void AudioSystem::reconcileSource(FrameContext& ctx, Listen& listen, const Heard& heard) {
    const Voices::iterator it = currentVoice(heard);
    const bool voiced = it != m_voices.end();
    if (!heard.source.playing) {
        if (voiced) {
            m_device.stopVoice(it->second.voice);
            m_voices.erase(it);
        }
        return;
    }

    if (voiced && !m_device.isVoiceActive(it->second.voice)) {
        m_device.stopVoice(it->second.voice);
        m_voices.erase(it);
        heard.source.playing = false;
        return;
    }

    Audio::VoiceParams params = voiceParamsOf(heard.source, heard.position);
    params.reverb = heard.acoustic && listen.rings;
    if (voiced) {
        followVoice(ctx, listen, it->second, heard, params);
    } else {
        startVoice(ctx, listen, heard, params);
    }
}

AudioSystem::Voices::iterator AudioSystem::currentVoice(const Heard& heard) {
    const Voices::iterator it = m_voices.find(heard.entity.slot());
    if (it == m_voices.end()) return it;
    // Comes before the check for a finished voice, so that a clip changed just as the old one ended still plays.
    if (it->second.entity == heard.entity && it->second.clip == heard.source.clip) return it;
    m_device.stopVoice(it->second.voice);
    m_voices.erase(it);
    return m_voices.end();
}

void AudioSystem::followVoice(
    FrameContext& ctx,
    Listen& listen,
    ActiveVoice& active,
    const Heard& heard,
    Audio::VoiceParams params
) {
    active.seenOnFrame = m_frame;
    if (!heard.acoustic) {
        active.blocked = 0.0f;
    } else {
        const bool turn = m_ear.asksOcclusion(heard.entity.slot());
        if (turn && !m_device.isOutOfEarshot(params)) {
            const EntityId body = bodyOf(ctx.scene, heard.entity);
            active.blocked = blockedShare(ctx, listen, heard.position, heard.source.minDistance, body);
        }
    }
    active.occlusion = m_ear.easeOcclusion(active.occlusion, active.blocked);
    params.occlusion = active.occlusion;
    params.bus       = active.bus;
    m_device.updateVoice(active.voice, params);
}

void AudioSystem::startVoice(
    FrameContext& ctx,
    Listen& listen,
    const Heard& heard,
    Audio::VoiceParams params
) {
    AudioSource& source = heard.source;
    // Cleared, so that it is not tried again in every frame.
    if (!ctx.resources.isAlive(source.clip)) {
        source.playing = false;
        return;
    }

    const AudioClipAsset& clip = ctx.resources.get(source.clip);
    warnIfNoListener(params.spatial);
    warnIfStereoSpatial(clip, params.spatial);

    params.occlusion = 0.0f;
    if (heard.acoustic) {
        const EntityId body = bodyOf(ctx.scene, heard.entity);
        params.occlusion = blockedShare(ctx, listen, heard.position, source.minDistance, body);
    }
    params.bus = busOf(ctx.project, source.bus);
    const Audio::VoiceId voice = m_device.play(clip, params);
    if (voice == 0) {
        source.playing = false;
        return;
    }
    m_voices.emplace(
        heard.entity.slot(),
        ActiveVoice{heard.entity, source.clip, voice, m_frame, params.occlusion, params.occlusion, params.bus}
    );
}

void AudioSystem::startPendingRequests(FrameContext& ctx, Listen& listen) {
    for (const Asked& asked : m_starting) {
        const PlaySoundEvent& request = asked.request;
        if (!ctx.resources.isAlive(request.clip)) continue;

        Audio::VoiceParams params = request.params;
        // Nothing can stop a request, so it must end by itself.
        params.loop = false;
        params.bus  = busOf(ctx.project, request.bus);

        if (m_device.isOutOfEarshot(params)) continue;

        params.occlusion = 0.0f;
        params.reverb    = false;
        if (listen.on && params.spatial && request.acoustics) {
            const EntityId body = bodyOf(ctx.scene, request.from);
            params.occlusion = blockedShare(ctx, listen, params.position, params.minDistance, body);
            params.reverb    = listen.rings;
        }

        const AudioClipAsset& clip = ctx.resources.get(request.clip);
        warnIfNoListener(params.spatial);
        warnIfStereoSpatial(clip, params.spatial);
        m_device.play(clip, params);
    }
}

void AudioSystem::playWeather(FrameContext& ctx, Listen& listen) {
    // A mesh that the world waits for in the middle of play holds no sound up.
    if (ctx.clock.isWorldWaiting()) return;
    const WeatherData* weather = ctx.scene.findState<WeatherData>();
    const float loudness = ctx.scene.environment().acoustics.weather;
    if (!weather || loudness <= 0.0f || !m_hasListener || !m_device.isOpen() || !ctx.clock.isWorldPlayed()) {
        m_weather.stop(m_device);
        return;
    }
    if (!listen.on) {
        m_covered = 0.0f;
        m_roof    = 0.0f;
    } else if (m_weather.sounds(*weather) && m_ear.asksOcclusion(WEATHER_TURN)) {
        const GatheredRays rays{world(ctx, listen)};
        m_covered = coveredSky(rays, m_listenerPosition);
        m_roof    = roofOver(rays, m_listenerPosition);
    }
    // A street or a square, whose houses hide a good part of the sky, is still out in the rain.
    m_sheltered = m_ear.easeOcclusion(m_sheltered, glm::smoothstep(OUTDOORS_HIDES, 1.0f, m_covered));
    m_roofed    = m_ear.easeOcclusion(m_roofed, m_roof);

    const WeatherSounds::Ear ear{m_listenerPosition, loudness, m_sheltered, m_roofed, busOf(ctx.project, {})};
    m_weather.follow(m_device, *weather, ctx.clock.deltaTime(), ear);
}

void AudioSystem::warnIfNoListener(bool spatial) {
    if (!spatial || m_hasListener || m_warnedNoListener || !m_device.isOpen()) return;

    m_warnedNoListener = true;
    LOG_WARNING(
        "A positioned sound started with no active AudioListener or camera in the scene - it "
        "is silent until one exists (non-spatial sources are unaffected)"
    );
}

void AudioSystem::warnIfStereoSpatial(const AudioClipAsset& asset, bool spatial) {
    if (!spatial || asset.channels() <= 1) return;
    if (!m_warnedStereoClips.insert(asset.name()).second) return;

    LOG_WARNING(
        "A positioned sound is playing the %u-channel clip '%s' - the mixer routes each "
        "channel to the output channel it was authored for and attenuates it there, so "
        "sound in one channel is never heard from the other side however the emitter "
        "moves; positioning wants a mono clip",
        asset.channels(),
        asset.name().c_str()
    );
}

void AudioSystem::stopEverything() {
    m_pending.clear();
    m_starting.clear();
    endWorld();
}

Audio::BusId AudioSystem::busOf(const Project& project, const std::string& bus) {
    const std::string& name = bus.empty() ? project.defaultSoundBus : bus;
    if (name.empty()) return 0;
    const std::vector<std::string>& buses = project.soundBuses;
    const auto listed = std::find(buses.begin(), buses.end(), name);
    if (listed != buses.end()) return deviceBus(static_cast<size_t>(listed - buses.begin()));
    if (m_unlistedBuses.insert(name).second) {
        LOG_WARNING("The bus '%s' is none of the project's soundBuses; a sound on it plays under the master alone", name.c_str());
    }
    return 0;
}

void AudioSystem::endWorld() {
    m_weather.stop(m_device);
    m_device.stopAllVoices();
    m_voices.clear();
    const auto old = [this](const Asked& asked) { return asked.world != m_worldEpoch; };
    m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(), old), m_pending.end());
    m_warnedNoListener = false;
    m_hasListener      = false;
    m_warnedStereoClips.clear();
    m_ear = {};
}

} // namespace Vkm::Engine
