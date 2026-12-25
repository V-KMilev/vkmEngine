#include "import/texture_import.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include <glm/gtc/packing.hpp>
#include "stb_image.h"

#include "io/asset/byte_stream.h"
#include "io/project/roots.h"
#include "decoded_image.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

namespace {

constexpr float HALF_FLOAT_MAX = 65504.0f;

// A brighter value becomes the largest half float, and not infinity.
uint16_t halfOf(float value) {
    return glm::packHalf1x16(std::min(value, HALF_FLOAT_MAX));
}

// A normal map is decoded with three channels, and then only x and y are kept. Asked for two channels, stb would return gray and alpha.
std::string decodeBytes(
    const unsigned char* bytes,
    int length,
    int fileChannels,
    TextureUsage usage,
    TextureAsset& out
) {
    const int channels = decodeChannels(fileChannels, usage);
    const int asked    = usage == TextureUsage::Normal ? 3 : channels;
    int width  = 0;
    int height = 0;
    int found  = 0;
    unsigned char* data = stbi_load_from_memory(bytes, length, &width, &height, &found, asked);
    if (!data) return stbi_failure_reason();

    // In size_t, because stb allows 2^24 pixels on each side.
    const size_t texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (usage == TextureUsage::Normal) {
        for (size_t i = 0; i < texels; ++i) {
            data[i * 2 + 0] = data[i * 3 + 0];
            data[i * 2 + 1] = data[i * 3 + 1];
        }
    }
    out.params.width          = static_cast<uint32_t>(width);
    out.params.height         = static_cast<uint32_t>(height);
    out.params.internalFormat = inferInternalFormat(channels, usage);
    out.pixelData.assign(data, data + texels * static_cast<size_t>(channels));
    stbi_image_free(data);
    return {};
}

std::string decodeHalfFloats(const unsigned char* bytes, int length, int fileChannels, TextureAsset& out) {
    const TextureInternalFormat format = halfFloatFormatOf(fileChannels);
    const int channels = static_cast<int>(channelsOf(format));
    const bool light = stbi_is_hdr_from_memory(bytes, length) != 0;

    int width  = 0;
    int height = 0;
    int found  = 0;
    void* data = light
        ? static_cast<void*>(stbi_loadf_from_memory(bytes, length, &width, &height, &found, channels))
        : static_cast<void*>(stbi_load_16_from_memory(bytes, length, &width, &height, &found, channels));
    if (!data) return stbi_failure_reason();

    const size_t texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t count  = texels * static_cast<size_t>(channels);

    out.params.width          = static_cast<uint32_t>(width);
    out.params.height         = static_cast<uint32_t>(height);
    out.params.internalFormat = format;
    out.pixelData.resize(count * sizeof(uint16_t));
    for (size_t i = 0; i < count; ++i) {
        const float value = light
            ? static_cast<const float*>(data)[i]
            : static_cast<float>(static_cast<const stbi_us*>(data)[i]) / 65535.0f;
        const uint16_t half = halfOf(value);
        std::memcpy(&out.pixelData[i * sizeof(uint16_t)], &half, sizeof(uint16_t));
    }
    stbi_image_free(data);
    return {};
}

} // namespace

std::string decodeTextureFromMemory(
    const unsigned char* bytes,
    size_t size,
    TextureUsage usage,
    TextureAsset& out
) {
    // stb takes the length as an int.
    constexpr size_t MAX_LENGTH = static_cast<size_t>(std::numeric_limits<int>::max());
    if (size > MAX_LENGTH) {
        return std::to_string(size) + " bytes, past the " + std::to_string(MAX_LENGTH) + " an image may be";
    }
    decodeImagesBottomUp();
    const int length = static_cast<int>(size);
    int width        = 0;
    int height       = 0;
    int fileChannels = 0;
    if (!stbi_info_from_memory(bytes, length, &width, &height, &fileChannels)) return stbi_failure_reason();
    const bool wide = usage == TextureUsage::Data
        && (stbi_is_hdr_from_memory(bytes, length) || stbi_is_16_bit_from_memory(bytes, length));
    return wide
        ? decodeHalfFloats(bytes, length, fileChannels, out)
        : decodeBytes(bytes, length, fileChannels, usage, out);
}

std::string decodeTextureFile(const std::string& path, TextureUsage usage, TextureAsset& out) {
    std::ifstream file(Roots::resolveProjectPath(path), std::ios::binary);
    if (!file) return "it cannot be opened";
    std::vector<uint8_t> bytes;
    if (!readRest(file, bytes)) return "it cannot be read";
    return decodeTextureFromMemory(bytes.data(), bytes.size(), usage, out);
}

} // namespace Vkm::Engine
