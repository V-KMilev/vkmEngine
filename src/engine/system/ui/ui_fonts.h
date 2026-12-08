#pragma once

#include <string>
#include <vector>

#include "resource/asset/font_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Load the engine's UI font (ENGINE_UI_FONT) and those that the project names (Project::fonts).
 *
 * The project's fonts that were loaded before are removed first. A font that cannot be loaded is reported, and text in it is not drawn.
 *
 * @param resources The manager that the host draws from.
 * @param fonts     By file name.
 */
void loadFonts(ResourceManager& resources, const std::vector<std::string>& fonts);

/**
 * @brief Find the font that a UIText names, or the engine's (ENGINE_UI_FONT) when it names none.
 *
 * @param resources Holds the fonts of loadFonts().
 * @param name      From UIText::font.
 * @return Invalid when none with that name is loaded.
 */
FontHandle uiFont(const ResourceManager& resources, const std::string& name);

} // namespace Vkm::Engine
