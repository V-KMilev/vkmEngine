#pragma once

#include "vkm_audio/device.h"

#include "audition.h"
#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

/**
 * @brief What a transport plays, and for which owner.
 *
 * A null clip leaves nothing to start.
 */
struct AuditionSource {
    AuditionOwner         owner;
    const AudioClipAsset* clip = nullptr;
};

/**
 * @brief Draw the buttons that audition one clip: Play, Pause or Resume, then Stop.
 *
 * @param idStr    A prefix for the ids of both buttons, unique in the window.
 * @param device   Plays the audition. While that cannot be heard (Audio::Device::isPlaying), Play is disabled.
 * @param audition The editor's one audition. Play replaces it, whoever started it.
 * @param source   This transport's clip and owner. While @p audition belongs to another owner, only Play is offered.
 * @param size     The side of each button, in screen pixels.
 */
void auditionTransport(
    const char* idStr,
    Audio::Device& device,
    Audition& audition,
    const AuditionSource& source,
    float size
);

/**
 * @brief Draw a slider over the audition's position.
 *
 * Dragging it seeks.
 *
 * @param idStr    The slider's id, unique in the window.
 * @param device   The device that plays the audition.
 * @param audition While it belongs to another owner than @p source, the slider is disabled.
 * @param source   The clip and its owner. With no clip, or one of no length, nothing is drawn.
 * @param width    In screen pixels, or -1 to fill the rest of the row.
 */
void auditionScrubber(
    const char* idStr,
    Audio::Device& device,
    const Audition& audition,
    const AuditionSource& source,
    float width
);

} // namespace Vkm::Engine
