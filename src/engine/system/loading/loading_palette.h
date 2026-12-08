#pragma once

#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief The loading screen's colors, as the display shows them (0xRRGGBB).
 *
 * The editor's look takes them too, so the screen that the editor shows while a world loads is in its own colors.
 */
namespace LoadingPalette {

inline constexpr uint32_t SHADE          = 0x08090B;
inline constexpr uint32_t RAISED         = 0x1F2026;
inline constexpr uint32_t TEXT           = 0xF3EEE7;
inline constexpr uint32_t TEXT_LABEL     = 0xBDB6AD;
inline constexpr uint32_t TEXT_SECONDARY = 0x938C85;
inline constexpr uint32_t ACCENT         = 0xE8875C;

} // namespace LoadingPalette

} // namespace Vkm::Engine
