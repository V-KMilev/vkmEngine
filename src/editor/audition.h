#pragma once

#include "vkm_audio/device.h"

#include "ecs/entity.h"
#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

/**
 * @brief Where an audition was started.
 *
 * The source is null when an Assets tile plays the clip.
 */
struct AuditionOwner {
    AudioClipHandle clip;
    EntityId        source;

    bool operator==(const AuditionOwner& other) const { return clip == other.clip && source == other.source; }
};

/// The one clip the editor is auditioning.
struct Audition {
    Audio::VoiceId voice = 0;
    AuditionOwner  owner;

    /// Stop the audition and forget it.
    void stop(Audio::Device& device) {
        device.stopVoice(voice);
        *this = Audition{};
    }
};

} // namespace Vkm::Engine
