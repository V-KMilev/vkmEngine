#pragma once

#include <cstdint>

namespace Vkm::Engine::Cook {

/**
 * @brief Compress 4x4 values of 8 bits into one BC4 (RGTC1) block.
 *
 * Both palettes of the format are tried: eight values between two endpoints, or six values plus exactly 0 and 255. Only integers are used, so every compiler gives the same bytes.
 *
 * @param values The 16 values, row by row.
 * @param block  Receives 8 bytes: the two endpoints, then an index of 3 bits for each value.
 */
void encodeBC4Block(const uint8_t values[16], uint8_t block[8]);

/**
 * @brief Compress 4x4 texels of two channels into one BC5 (RGTC2) block: two BC4 blocks, red and then green.
 *
 * @param texels The 16 texels, row by row, each with its red and then its green.
 * @param block  Receives 16 bytes.
 */
void encodeBC5Block(const uint8_t texels[32], uint8_t block[16]);

} // namespace Vkm::Engine::Cook
