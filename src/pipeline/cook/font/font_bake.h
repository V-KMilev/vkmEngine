#pragma once

#include <filesystem>
#include <string>

#include "resource/asset/font_asset.h"

namespace Vkm::Engine::Cook {

inline constexpr float FONT_BAKE_PIXELS = 128.0f;  ///< The height at which every font is baked, in pixels.

/**
 * @brief Bake the font in @p file into a FontAsset, as a signed distance field with a height of FONT_BAKE_PIXELS.
 *
 * @param file The font file (FONT_EXTENSIONS).
 * @param out  Receives the font. Its name is not changed.
 * @param why  Receives the reason when it fails, as text that follows the file's name.
 * @return False when the file cannot be read as a font.
 */
[[nodiscard]] bool bakeFont(const std::filesystem::path& file, FontAsset& out, std::string& why);

} // namespace Vkm::Engine::Cook
