#pragma once

#include <glm/glm.hpp>

#include "vkm_audio/device.h"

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
    Audio::VoiceParams params;            ///< AudioSystem sets `occlusion` and `reverb`.
    bool               acoustics = true;  ///< Whether the world's colliders muffle it and give it reverb.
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
};

} // namespace Vkm::Engine
