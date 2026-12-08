#pragma once

#include <string>

#include <glm/glm.hpp>

#include "vkm_audio/device.h"

#include "base/math/random.h"
#include "ecs/entity.h"
#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

/**
 * @brief Asks for a clip to be played once, where no AudioSource fits: on an entity that is about to be destroyed, or for a sound that overlaps itself.
 *
 * The sound cannot be stopped or moved, and `loop` is ignored. One sent while a tick is replayed is not heard.
 */
struct PlaySoundEvent {
    AudioClipHandle    clip;
    Audio::VoiceParams params;            ///< AudioSystem sets `occlusion` and `reverb`, and `bus` from the bus named below.
    bool               acoustics = true;  ///< Whether the world's colliders muffle it and give it reverb.
    std::string        bus{};             ///< One of the project's soundBuses, as AudioSource::bus. Empty plays it on the defaultSoundBus.
    EntityId           from{};            ///< Its body does not muffle the sound. May be null.

    /**
     * @brief A request to play @p clip once at @p position.
     *
     * @param clip     An invalid handle plays nothing.
     * @param position In world space.
     * @param volume   A linear gain.
     * @return A sound with a position, and the default for everything else.
     */
    static PlaySoundEvent at(AudioClipHandle clip, const glm::vec3& position, float volume = 1.0f) {
        PlaySoundEvent event{clip, {}};
        event.params.position = position;
        event.params.volume   = volume;
        return event;
    }

    /**
     * @brief A request to play @p clip once with no place, the same wherever the ear is, as for a menu's click.
     *
     * @param clip   An invalid handle plays nothing.
     * @param volume A linear gain.
     * @return A flat sound, with the default for everything else.
     */
    static PlaySoundEvent flat(AudioClipHandle clip, float volume = 1.0f) {
        PlaySoundEvent event{clip, {}};
        event.params.spatial = false;
        event.params.volume  = volume;
        return event;
    }

    /**
     * @brief Change the pitch and the volume at random, so that a sound heard often does not repeat itself.
     *
     * @param spread The most that each changes by, as a share. With 0, neither does.
     */
    void vary(float spread) {
        if (spread <= 0.0f) return;
        params.volume *= 1.0f + Math::Random::range(-spread, spread);
        params.pitch  *= 1.0f + Math::Random::range(-spread, spread);
    }
};

} // namespace Vkm::Engine
