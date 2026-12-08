#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "vkm_platform/window/window.h"

#include "io/asset/asset_folder.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"

#include "decoded_image.h"
#include "engine.h"

namespace Vkm::App {

/**
 * @brief The icon for the window of @p project: the one that its project.json names, or the engine's.
 *
 * The engine's is also used when the named one is refused (decodeIcon).
 *
 * @param project The project. A host without one passes a default Project.
 * @return The pixels. They are invalid only when the engine's own icon cannot be read.
 */
inline Engine::DecodedImage windowIcon(const Engine::Project& project) {
    if (!project.icon.empty()) {
        Engine::DecodedImage own = Engine::decodeIcon(project.icon);
        if (own.isValid()) return own;
    }
    return Engine::decodeIcon(Engine::AssetFolder::engine().resolve(Engine::ENGINE_ICON).string());
}

/**
 * @brief Open the window of a host that draws, with @p icon.
 *
 * Call it after Host::start() and before the first frame.
 *
 * @param engine  The engine, which owns the window.
 * @param title   The text of the title bar.
 * @param mode    The mode it opens in.
 * @param surface The part of the host's render backend that connects it to the window.
 * @param icon    The icon, from windowIcon(). With an invalid one the window keeps the icon of the system.
 */
inline void openWindow(
    Engine::Engine& engine,
    const std::string& title,
    Platform::WindowMode mode,
    std::unique_ptr<Platform::WindowSurface> surface,
    const Engine::DecodedImage& icon
) {
    Platform::Window& window = engine.openWindow(title, mode, std::move(surface));
    if (!icon.isValid()) return;

    // A decoded image has its bottom row first. A window needs the top row first.
    const size_t row = static_cast<size_t>(icon.width) * 4;
    std::vector<uint8_t> topDown(icon.pixels.size());
    for (size_t y = 0; y < icon.height; ++y) {
        std::copy_n(icon.pixels.data() + (icon.height - 1 - y) * row, row, topDown.data() + y * row);
    }
    window.setIcon(topDown.data(), static_cast<int>(icon.width), static_cast<int>(icon.height));
}

} // namespace Vkm::App
