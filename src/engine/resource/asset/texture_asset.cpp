#include "resource/asset/texture_asset.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

std::string TextureUse::spelled() const {
    std::string text = Reflect::enumName(usage);
    if (alpha != TextureAlpha::Blended) text += std::string("/") + Reflect::enumName(alpha);
    if (!pairedNormal.empty()) text += "+" + pairedNormal;
    return text;
}

bool TextureUse::fromSpelling(const std::string& text, TextureUse& out) {
    // Everything after the first '+' is the normal map's name, whatever it contains.
    const std::string_view head = std::string_view(text).substr(0, text.find('+'));
    const size_t slash = head.find('/');
    TextureUse read;
    if (!Reflect::enumFromNameChecked(head.substr(0, slash), read.usage)) return false;
    if (slash != std::string_view::npos
        && !Reflect::enumFromNameChecked(head.substr(slash + 1), read.alpha)) return false;
    if (head.size() < text.size()) read.pairedNormal = text.substr(head.size() + 1);
    out = std::move(read);
    return true;
}

std::string findTextureFault(const TextureAsset& texture) {
    return findTextureFault(texture.params, texture.pixelData.size());
}

std::string findTextureFault(const TextureParams& params, uint64_t pixelBytes) {
    const std::string size = std::to_string(params.width) + "x" + std::to_string(params.height);
    if (std::max(params.width, params.height) > MAX_TEXTURE_EDGE) {
        return size + " texels, past the " + std::to_string(MAX_TEXTURE_EDGE) + " an edge may hold";
    }
    // With only some of the levels, the graphics card treats a mipmapped texture as incomplete, and it reads as black.
    const uint32_t chain = mipChainLength(params.width, params.height);
    if (chain == 0 || (params.mipLevels != 1 && params.mipLevels != chain)) {
        return std::to_string(params.mipLevels) + " level(s) for " + size + ", which has "
            + std::to_string(chain);
    }
    // Each level is checked by division, as sides read from a file could make the sum of the bytes wrap.
    const uint64_t unitBytes = textureUnitBytes(params);
    uint64_t left = pixelBytes;
    bool fits = true;
    for (uint32_t level = 0; fits && level < params.mipLevels; ++level) {
        const uint64_t units = textureLevelUnits(params, level);
        fits = units <= left / unitBytes;
        if (fits) left -= units * unitBytes;
    }
    if (!fits || left != 0) {
        return std::to_string(pixelBytes) + " pixel byte(s) are not "
            + std::to_string(params.mipLevels) + " level(s) of " + size;
    }
    return {};
}

} // namespace Vkm::Engine
