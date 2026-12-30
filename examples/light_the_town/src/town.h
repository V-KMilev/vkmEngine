#pragma once

#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>

#include "system/script/behavior_api.h"

namespace Town {

namespace Engine = Vkm::Engine;

/// Sent once when a lamp is lit, as its light starts to fade up.
struct LampLit {
    Engine::EntityId lamp;
};

/// A level's medal for its time, the best last.
enum class Medal { None, Bronze, Silver, Gold, Count };

} // namespace Town

VKM_ENUM_NAMES(::Town::Medal, "None", "Bronze", "Silver", "Gold")

namespace Town {

/// Sent once at each lamp that the level's best has a time for, as the round counts it.
struct Split {
    float seconds = 0.0f;  ///< This level's time at the lamp less its best's at as many lamps: below 0 ahead of it
};

/// Sent once when the last lamp of a level is lit, after the round has kept its bests.
struct LevelLit {
    float seconds = 0.0f;  ///< The level's own time
    Medal medal   = Medal::None;
};

/// One of the town's levels, as the menus list it.
struct Level {
    std::string title;
    std::string scene;
    float       gold   = 60.0f;
    float       silver = 80.0f;
    float       bronze = 110.0f;
};

/// @p seconds as a clock shows them: minutes, then seconds in two places.
inline std::string clockText(float seconds) {
    const int whole = static_cast<int>(seconds);
    char text[16];
    std::snprintf(text, sizeof(text), "%d:%02d", whole / 60, whole % 60);
    return text;
}

/// @p seconds gained on a best, below 0, or lost on it, with the sign.
inline std::string gapText(float seconds) {
    return (seconds < 0.0f ? "-" : "+") + clockText(std::abs(seconds));
}

/// @p part of @p whole, as a count shows it.
inline std::string outOf(int part, int whole) {
    return std::to_string(part) + " / " + std::to_string(whole);
}

/// The @p parts that say something, side by side.
inline std::string joined(std::initializer_list<std::string> parts) {
    std::string line;
    for (const std::string& part : parts) {
        if (!part.empty()) line += (line.empty() ? "" : "  \u2022  ") + part;
    }
    return line;
}

/// What the banner and the end screen say of the level of @p title once lit.
inline std::string litText(const std::string& title) {
    return title + " IS LIT";
}

/**
 * @brief @p medal's name, and none for Medal::None.
 *
 * The texts that show it draw it in capitals (UIText::capitals).
 */
inline std::string medalText(Medal medal) {
    return medal == Medal::None ? "" : Engine::Reflect::enumName(medal);
}

} // namespace Town

VKM_REFLECT_BEGIN(::Town::Level)
    VKM_F(title, "Its round's title, which its bests are kept under")
    VKM_F(scene, "Its scene, relative to the project")
    VKM_F(gold, 0.0f, 600.0f, "The most seconds it may take for gold")
    VKM_F(silver, 0.0f, 600.0f, "For silver")
    VKM_F(bronze, 0.0f, 600.0f, "For bronze")
VKM_REFLECT_END()
