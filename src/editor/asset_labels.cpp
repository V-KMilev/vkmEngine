#include "asset_labels.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "resource/asset/audio_clip_asset.h"

namespace Vkm::Engine {

std::string_view assetFileStem(std::string_view name) {
    const std::string_view file = name.substr(0, name.find(':'));
    if (file.find_first_of("/.") == std::string_view::npos) return {};
    const size_t slash = file.find_last_of('/');
    std::string_view stem = slash == std::string_view::npos ? file : file.substr(slash + 1);
    const size_t dot = stem.find_last_of('.');
    if (dot != std::string_view::npos && dot > 0) stem = stem.substr(0, dot);
    return stem;
}

std::string assetShortName(const std::string& name) {
    const std::string_view stem = assetFileStem(name);
    return stem.empty() ? name.substr(name.rfind(':') + 1) : std::string(stem);
}

std::string assetCaption(std::string_view name) {
    const std::string_view stem = assetFileStem(name);
    if (stem.empty()) return std::string(name);
    const std::string_view rest = name.substr(std::min(name.find(':'), name.size()));
    std::string caption;
    caption.reserve(stem.size() + rest.size());
    caption.append(stem).append(rest);
    return caption;
}

std::string clipFacts(const AudioClipAsset& clip) {
    const uint32_t channels = clip.channels();
    char layout[16];
    if      (channels == 1) std::snprintf(layout, sizeof(layout), "mono");
    else if (channels == 2) std::snprintf(layout, sizeof(layout), "stereo");
    else                    std::snprintf(layout, sizeof(layout), "%u ch", channels);
    const double seconds   = clip.duration();
    const double megabytes = static_cast<double>(clip.sampleCount() * sizeof(int16_t)) / (1024.0 * 1024.0);
    char facts[64];
    std::snprintf(facts, sizeof(facts), "%.2fs; %s %u Hz; %.1f MB", seconds, layout, clip.sampleRate(), megabytes);
    return facts;
}

EditorIcon assetIcon(AssetType type) {
    switch (type) {
        case AssetType::Mesh:          return EditorIcon::Mesh;
        case AssetType::Texture:       return EditorIcon::Texture;
        case AssetType::Material:      return EditorIcon::Material;
        case AssetType::Skeleton:      return EditorIcon::Skeleton;
        case AssetType::AnimationClip: return EditorIcon::Anim;
        case AssetType::AudioClip:     return EditorIcon::Audio;
        case AssetType::Terrain:       return EditorIcon::Terrain;
        case AssetType::Font:          return EditorIcon::UIText;
        case AssetType::Count:         break;
    }
    return EditorIcon::None;
}

} // namespace Vkm::Engine
