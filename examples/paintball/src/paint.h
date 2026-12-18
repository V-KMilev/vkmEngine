#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <string_view>
#include <vector>

#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// The paints, each also a player's name on the HUD.
enum class PaintColor : uint8_t { Red, Blue, Green, Yellow, Count };

/// Every paint. A player is given the first in this order that nobody shoots.
inline constexpr PaintColor PAINTS[] = {
    PaintColor::Red,
    PaintColor::Blue,
    PaintColor::Green,
    PaintColor::Yellow,
};
static_assert(
    std::size(PAINTS) == static_cast<size_t>(PaintColor::Count),
    "a paint left out of PAINTS is never given"
);

/// The paint a player shoots. The server writes it, as its player asks.
struct Paint {
    PaintColor color = PaintColor::Red;
};

/// Where one shot landed, as the server judged it.
struct Shot {
    glm::vec3        landed   = {0.0f, 0.0f, 0.0f};
    glm::vec3        normal   = {0.0f, 0.0f, 0.0f};
    Engine::EntityId struck;
    bool             onPlayer = false;
};

/// What a player's marker did this round, as the server counts it.
struct Score {
    static constexpr size_t KEPT = 4;  ///< The latest shots `latest` holds. An end that looks after more than these shows only these.

    uint32_t          hits  = 0;
    uint32_t          shots = 0;
    std::vector<Shot> latest;
};

/// The part of a player the player sees from, and where a shot starts.
inline constexpr std::string_view EYE = "Eye";

/// Whether a player in the yard shoots @p color.
inline bool isWorn(Engine::Scene& scene, PaintColor color) {
    bool worn = false;
    scene.forEach<Paint>([&](Engine::EntityId, Paint& paint) { worn = worn || paint.color == color; });
    return worn;
}

/**
 * @brief The paint each player chose, kept by the authority when a round's restart spawns every player anew.
 */
inline std::map<Engine::PlayerId, PaintColor>& keptPaints() {
    static std::map<Engine::PlayerId, PaintColor> s_kept;
    return s_kept;
}

/// The paint @p player shoots as they join or a round starts: the one they kept unless another in the yard shoots it, else the first nobody shoots.
inline PaintColor paintFor(Engine::Scene& scene, Engine::PlayerId player) {
    const auto kept = keptPaints().find(player);
    if (kept != keptPaints().end() && !isWorn(scene, kept->second)) return kept->second;
    for (const PaintColor paint : PAINTS) {
        if (!isWorn(scene, paint)) return paint;
    }
    return PaintColor::Red;
}

} // namespace Paintball

VKM_ENUM_NAMES(::Paintball::PaintColor, "Red", "Blue", "Green", "Yellow")

VKM_REFLECT_BEGIN(::Paintball::Paint)
    VKM_F(color)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Shot)
    VKM_F(landed, "Where it struck: in the world, or on Struck in its own frame")
    VKM_F(normal, "Out of the face it struck, in the same frame; zero for a shot into the sky")
    VKM_F(struck, "The player it struck, where this end holds them")
    VKM_F(onPlayer, "Whether it struck a player, held here or not")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Score)
    VKM_F(hits, "Other players struck")
    VKM_F(shots, "Shots fired")
    VKM_F(latest, "The latest shots, newest first")
VKM_REFLECT_END()
