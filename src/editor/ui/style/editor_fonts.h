#pragma once

#include <filesystem>
#include <string_view>

namespace Vkm::Engine {

/// The path of the font file @p name in the engine's fonts folder.
std::filesystem::path editorFontFile(std::string_view name);

/**
 * @brief Load the editor's two fonts into the current ImGui context's atlas: the text face, then the heading face.
 *
 * ImGui draws text in the first font.
 *
 * A file's name can be in any script, so Roboto supplies the characters that Geist lacks. When a face fails to load, the log says so and another font takes its place.
 */
void loadEditorFonts();

} // namespace Vkm::Engine
