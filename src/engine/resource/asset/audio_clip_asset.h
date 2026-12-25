#pragma once

#include "vkm_audio/clip.h"

#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief A sound: a clip that vkmAudio decoded, as an asset.
 *
 * It is loaded whole and not streamed.
 */
struct AudioClipAsset : public Resource, public Audio::Clip {};

using AudioClipHandle = Handle<AudioClipAsset>;

} // namespace Vkm::Engine
