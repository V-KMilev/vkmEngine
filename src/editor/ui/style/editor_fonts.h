#pragma once

#include <filesystem>
#include <string_view>

namespace Vkm::Engine {

/// The font file of the editor's icons.
constexpr std::string_view ICON_FONT = "lucide.ttf";

/// The path of the font file @p name in the engine's fonts folder.
std::filesystem::path editorFontFile(std::string_view name);

/**
 * @brief Load the editor's fonts into the current ImGui context's atlas: the text face, the heading face, then the code face, whose letters are all equally wide.
 *
 * ImGui draws text in the first font.
 *
 * A file's name can be in any script, so a second font supplies the characters that Geist lacks: Roboto, and in the code face JuliaMono, which also has the signs that programs draw in a terminal. The icons' font draws the few signs that neither has, such as a check mark in a text. When a face fails to load, the log says so and another font takes its place.
 */
void loadEditorFonts();

} // namespace Vkm::Engine
