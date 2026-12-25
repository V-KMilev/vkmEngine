#pragma once

#include <string>

#include <glm/glm.hpp>

#include "vkm_audio/device.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief Plays one sound at a time, in the world or without a place.
 *
 * A spatial one needs a clip with one channel.
 */
struct AudioSource {
    AssetRef<AudioClipAsset> clip;

    float volume = 1.0f;
    float pitch  = 1.0f;
    bool  loop   = false;

    std::string bus;

    bool spatial = true;

    bool playOnStart = true;

    float minDistance = Audio::VoiceParams{}.minDistance;

    float maxDistance = Audio::VoiceParams{}.maxDistance;

    Audio::Rolloff rolloff = Audio::Rolloff::Linear;

    bool acoustics = true;

    int priority = 0;

    bool playing = false;  ///< What the source should do. The engine clears it when a sound without `loop` has ended. Not saved.
    bool started = false;  ///< Whether playOnStart has started it. Not saved.
};

/**
 * @brief What the mixer needs to play a source, without the occlusion and the reverb that AudioSystem adds.
 *
 * @param source   The source.
 * @param position In world space. Only a spatial source uses it.
 * @return The parameters of the voice.
 */
inline Audio::VoiceParams voiceParamsOf(const AudioSource& source, const glm::vec3& position) {
    Audio::VoiceParams params;
    params.volume      = source.volume;
    params.pitch       = source.pitch;
    params.loop        = source.loop;
    params.spatial     = source.spatial;
    params.position    = position;
    params.minDistance = source.minDistance;
    params.maxDistance = source.maxDistance;
    params.rolloff     = source.rolloff;
    params.priority    = source.priority;
    return params;
}

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Audio::Rolloff, "Linear", "Inverse")

VKM_REFLECT_BEGIN(::Vkm::Engine::AudioSource)
    VKM_F(clip, "The sound it plays")
    VKM_F(volume, 0.0f, 2.0f, "Gain, multiplied into the listener's")
    VKM_F(pitch, 0.1f, 4.0f, "Playback rate; it shifts the pitch too")
    VKM_F(loop, "Starts over at the end")
    VKM_F(bus, "One of the project's soundBuses, read when the sound starts. The player sets its volume under the master. Empty plays it on the project's defaultSoundBus")
    VKM_F(spatial, "Placed in the world, fading with distance; off for music and UI")
    VKM_F(playOnStart, "Starts by itself on Play, never while a scene is only open")
    VKM_F(minDistance, 0.0f, 1000.0f, "Full volume inside this radius: the emitter's size")
    VKM_F(maxDistance, 0.0f, 5000.0f, "Silent at this radius")
    VKM_F(rolloff, "Between the two: Linear straight, Inverse steep near the source")
    VKM_F(acoustics, "Shaped by the colliders: muffled behind a wall, ringing in a room; off to cut through")
    VKM_F(priority, -100.0f, 100.0f, "When too many play, the lower priority gives way")
VKM_REFLECT_END()
