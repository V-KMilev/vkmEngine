#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>

#include <glm/gtc/color_space.hpp>

#include "net/replication/count_watch.h"
#include "system/script/behavior_api.h"

#include "paint.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

class Marker;
class Match;
struct Round;

/// The crosshair the player picks in SETTINGS: the game's Crosshair choice, by the option's index.
enum class Crosshair : uint8_t { Ticks, TicksAndDot, Dot, Ring };

/// @p paint as the UI draws it, at @p opacity: the palette is the paint's in the world, and the UI blends in display space.
inline glm::vec4 shownColor(const Palette& palette, PaintColor paint, float opacity = 1.0f) {
    return glm::vec4(glm::convertLinearToSRGB(glm::vec3(palette.of(paint))), opacity);
}

/// Whole seconds left, rounded up, so the last second counts 1.
inline int wholeSeconds(float seconds) {
    return static_cast<int>(std::ceil(std::max(seconds, 0.0f)));
}

/// @p seconds left as a clock shows them, as 1:05.
inline std::string clockText(float seconds) {
    const int whole = wholeSeconds(seconds);
    return std::to_string(whole / 60) + (whole % 60 < 10 ? ":0" : ":") + std::to_string(whole % 60);
}

/// @p count out of @p of, as 7 / 20.
inline std::string outOf(int count, int of) {
    return std::to_string(count) + " / " + std::to_string(of);
}

/**
 * @brief The HUD of the player at this end: their score, the round's clock, the best of the others, who put whom out, the crosshair and the hit mark, the paint over the eye as a ball strikes, protection, the hits and the paint left, the reload, the countdown and the out screen.
 *
 * Offline it is the practice's: targets, clock and best.
 *
 * Online, the scoreboard stands in for all of it while Scores is held, and by itself, to music, once a round is over: the winner, the count to the next round, and a row for each player, most points first, this end's marked. It reads the replicated Player, Ammo and Round every frame. A server, which seats no player here, shows nothing. The crosshair is the one the player picked (choice()).
 */
class Hud : public Engine::Behavior<Hud> {
    public:
        void onUpdate(float dt) override;

    public:
        float feedSeconds = 4.0f;

    private:
        /// A line of the feed: who put whom out, shown until a time.
        struct FeedLine {
            PaintColor shooter = PaintColor::Red;
            PaintColor victim  = PaintColor::Red;
            PaintColor own     = PaintColor::Red;  ///< This end's then, which the line calls YOU: a player can change paint while it shows.
            double     until   = 0.0;
        };

        void showPaint(const Player& mine, const Marker& marker, const Ammo& ammo);
        /// The crosshair's parts that the player's pick shows, in @p own paint.
        void showAim(const glm::vec4& own);
        void showRound(const Player& mine, const Palette& palette, const Match& match, const Round& round);
        void showScores(const Player& mine, const Palette& palette, const Match& match, const Round& round);
        void showFeed(PaintColor own, const Palette& palette);
        /// The paint over the eye as a ball strikes this end's player, and the out screen.
        void showPainted(const Player& mine, const Palette& palette);

        float                                  m_hit    = 0.0f;  ///< The hit mark's opacity: 1 as the server counts a hit, then fading.
        float                                  m_struck = 0.0f;  ///< The opacity of the paint over the eye: 1 as a ball strikes, then fading.
        Engine::CountWatch                     m_hits;
        Engine::CountWatch                     m_taken;
        std::map<uint32_t, Engine::CountWatch> m_outs;           ///< Each player's outs, by their entity's slot.
        std::array<FeedLine, 3>                m_feed{};         ///< Newest first.
};

} // namespace Paintball

VKM_BEHAVIOR(::Paintball::Hud)
    VKM_F(feedSeconds, 0.5f, 30.0f, "Seconds a line of who put whom out shows")
VKM_REFLECT_END()
