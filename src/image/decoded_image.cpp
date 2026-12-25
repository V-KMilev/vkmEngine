#define VKM_LOG_CATEGORY "LOADER"

#include "decoded_image.h"

#include <cstddef>
#include <cstring>
#include <fstream>

#include "stb_image.h"

#include "vkm_log/logger.h"

#include "io/project/project.h"
#include "io/project/roots.h"

namespace Vkm::Engine {

namespace {

constexpr unsigned char PNG_SIGNATURE[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

} // namespace

DecodedImage decodeImageRGBA(const std::string& filePath) {
    DecodedImage image;
    const std::string resolved = Roots::resolveProjectPath(filePath).string();

    decodeImagesBottomUp();

    int width     = 0;
    int height    = 0;
    int channels  = 0;
    stbi_uc* data = stbi_load(resolved.c_str(), &width, &height, &channels, 4);

    if (!data) {
        LOG_ERROR("Failed to decode image '%s': %s", resolved.c_str(), stbi_failure_reason());
        return image;
    }

    image.width  = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);

    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
    image.pixels.assign(data, data + count);

    stbi_image_free(data);
    return image;
}

DecodedImage decodeIcon(const std::string& filePath) {
    const std::string resolved = Roots::resolveProjectPath(filePath).string();
    std::ifstream file(resolved, std::ios::binary);
    if (!file) {
        LOG_WARNING("Icon '%s' does not open", resolved.c_str());
        return {};
    }
    unsigned char head[sizeof(PNG_SIGNATURE)] = {};
    const bool read = static_cast<bool>(file.read(reinterpret_cast<char*>(head), sizeof(head)));
    if (!read || std::memcmp(head, PNG_SIGNATURE, sizeof(head)) != 0) {
        LOG_WARNING("Icon '%s' is not a PNG", resolved.c_str());
        return {};
    }
    // The size comes from the header, so a huge image is refused before anything is decoded.
    int width    = 0;
    int height   = 0;
    int channels = 0;
    const int most = static_cast<int>(Project::MAX_ICON_SIDE);
    if (stbi_info(resolved.c_str(), &width, &height, &channels) && (width > most || height > most)) {
        LOG_WARNING("Icon '%s' is %dx%d, past %d a side", resolved.c_str(), width, height, most);
        return {};
    }
    return decodeImageRGBA(resolved);
}

void decodeImagesBottomUp() {
    stbi_set_flip_vertically_on_load_thread(1);
}

} // namespace Vkm::Engine
