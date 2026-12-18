#pragma once

#include <string>

#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

class AssetFolder;

inline constexpr float IDENT_SECONDS = 10.0f;  ///< The ident's length in seconds, its fades included. The splash shader times its reveal by it.

/**
 * @brief An image the splash shows, by its name in its folder: the engine's for its ident, the project's for a game's logos.
 *
 * Named, not loaded, as the splash shows before any world holds assets. The three fields are its key in the backend's cache.
 */
struct SplashImage {
    AssetFolder* folder = nullptr;  ///< Null with no name.
    std::string  name;              ///< Empty for none.
    TextureUse   use;

    bool operator==(const SplashImage& other) const {
        return folder == other.folder && name == other.name && use == other.use;
    }
    bool operator!=(const SplashImage& other) const { return !(*this == other); }
};

/**
 * @brief What the splash looks like this frame, or nothing; SplashSystem's product.
 */
struct SplashFrame {
    SplashImage logo;             ///< No name for none.
    SplashImage shape;            ///< An ident's: how far inside its logo each texel is (gray inside, alpha outside), for its edge and bevel. None for a game's logo.
    SplashImage glow;             ///< An ident's: its logo's coverage blurred past its edges (gray near, alpha wide), the light it gives off hot. None for a game's logo.
    SplashImage caption;          ///< A line shown small at the screen's foot; or none.
    bool        reveal  = false;  ///< An ident's: lit by a comet's light that strikes it, not faded in.
    float       opacity = 0.0f;   ///< 0..1.
    float       time    = 0.0f;   ///< Seconds since this entry began, its fade in included.

    bool isShowing() const { return !logo.name.empty(); }
};

} // namespace Vkm::Engine
