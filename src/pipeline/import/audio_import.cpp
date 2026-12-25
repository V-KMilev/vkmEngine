#define VKM_LOG_CATEGORY "IMPORT"

#include "import/audio_import.h"

#include <utility>

#include "vkm_audio/decode.h"
#include "vkm_log/logger.h"

namespace Vkm::Engine {

bool decodeSound(const std::filesystem::path& path, AudioClipAsset& clip) {
    Audio::Clip decoded;
    // For every other result vkmAudio has logged the reason.
    if (Audio::decodeFile(path, decoded, MAX_CLIP_BYTES) != Audio::Decoded::Whole) return false;
    LOG_DEBUG(
        "Decoded sound '%s' (%.2fs, %u channel(s), %u Hz)",
        path.string().c_str(),
        static_cast<double>(decoded.duration()),
        decoded.channels(),
        decoded.sampleRate()
    );
    static_cast<Audio::Clip&>(clip) = std::move(decoded);
    return true;
}

} // namespace Vkm::Engine
