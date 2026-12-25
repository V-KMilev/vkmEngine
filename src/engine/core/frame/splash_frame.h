#pragma once

#include "core/frame/named_image.h"

namespace Vkm::Engine {

inline constexpr float IDENT_SECONDS = 10.0f;  ///< The ident's length in seconds, its fades included. The splash shader times its reveal by it.

/**
 * @brief What the splash looks like this frame, or nothing; SplashSystem's product.
 */
struct SplashFrame {
    NamedImage logo;             ///< No name for none.
    NamedImage shape;            ///< An ident's: how far inside its logo each texel is (gray inside, alpha outside), for its edge and bevel. None for a game's logo.
    NamedImage glow;             ///< An ident's: its logo's coverage blurred past its edges (gray near, alpha wide), the light it gives off hot. None for a game's logo.
    NamedImage caption;          ///< A line shown small at the screen's foot; or none.
    bool       reveal  = false;  ///< An ident's: lit by a comet's light that strikes it, not faded in.
    float      opacity = 0.0f;   ///< 0..1.
    float      time    = 0.0f;   ///< Seconds since this entry began, its fade in included.
    bool       ending  = false;  ///< The last entry is fading out.

    bool isShowing() const { return !logo.name.empty(); }
};

} // namespace Vkm::Engine
