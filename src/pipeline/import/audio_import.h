#pragma once

#include <cstddef>
#include <filesystem>

#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

inline constexpr size_t MAX_CLIP_BYTES = size_t{256} << 20;  ///< The most bytes that the samples of an imported sound can take. A longer file is refused, because a header can claim any length.

/**
 * @brief Decode a whole sound file into @p clip, at the file's sample rate and with its channels.
 *
 * @param path The sound file.
 * @param clip Receives the sound. It is not changed when the function fails.
 * @return False when the file cannot be decoded, is empty, holds no sound that a clip can have, or is longer than MAX_CLIP_BYTES. The reason is logged.
 */
bool decodeSound(const std::filesystem::path& path, AudioClipAsset& clip);

} // namespace Vkm::Engine
