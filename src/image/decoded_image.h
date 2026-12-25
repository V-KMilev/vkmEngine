#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Vkm::Engine {

/**
 * @brief An image as 8-bit RGBA pixels.
 *
 * It is not an asset, because a host opens it by path: a project's icon, and the pictures of the editor's start screen, where no project is open. The bottom row comes first.
 */
struct DecodedImage {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> pixels;  ///< width * height * 4 bytes, without gaps.

    bool isValid() const { return width > 0 && height > 0 && !pixels.empty(); }
};

/**
 * @brief Read an image file as 8-bit RGBA.
 *
 * An image with fewer channels is expanded to four. An error is logged, and nothing is thrown.
 *
 * @param filePath A PNG, JPG, TGA or BMP file, as a path from the project.
 * @return The pixels. On an error, isValid() is false.
 */
DecodedImage decodeImageRGBA(const std::string& filePath);

inline constexpr std::string_view ICON_EXTENSION = ".png";  ///< The only type that decodeIcon() accepts.

/**
 * @brief Read a game's icon (Project::icon): a PNG of at most Project::MAX_ICON_SIDE pixels on each side.
 *
 * @param filePath The icon, as a path from the project.
 * @return The pixels. For any other file, isValid() is false and the log says why.
 */
DecodedImage decodeIcon(const std::string& filePath);

/**
 * @brief Make stb return the bottom row of an image first, in the calling thread.
 *
 * Call it before every decode with stb. The setting is the thread's own.
 */
void decodeImagesBottomUp();

} // namespace Vkm::Engine
