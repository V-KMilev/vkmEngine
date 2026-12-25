#pragma once

#include <cstddef>
#include <string>

#include "resource/asset/texture_asset.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

/**
 * @brief Decode an image file that is in memory, such as a PNG or JPG inside a model.
 *
 * Every texture is imported by these rules.
 *
 * A color is stored as sRGB and a normal as x and y, with one byte for each channel (decodeChannels). Other data is kept as half floats when the file has more precision than that (halfFloatFormatOf). Only the size, the format and the pixels are set.
 *
 * @param bytes The content of the image file.
 * @param size  Its length in bytes.
 * @param usage What the texels mean, which decides how they are stored.
 * @param out   Receives the texture. It is not changed when the function fails.
 * @return The reason when it fails; empty when it works.
 */
std::string decodeTextureFromMemory(
    const unsigned char* bytes,
    size_t size,
    TextureUsage usage,
    TextureAsset& out
);

/**
 * @brief Decode a texture file by the rules of decodeTextureFromMemory().
 *
 * @param path  The file, as an absolute path or one from the project's root. On a worker it must be absolute, because the project's root can change meanwhile.
 * @param usage What the texels mean, which decides how they are stored.
 * @param out   Receives the texture. It is not changed when the function fails.
 * @return The reason when it fails; empty when it works.
 */
std::string decodeTextureFile(const std::string& path, TextureUsage usage, TextureAsset& out);

} // namespace Vkm::Engine
