#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "base/math/rotation.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "resource/asset/material_asset.h"
#include "system/script/behavior_api.h"

namespace Paintball {

namespace Engine = Vkm::Engine;

/// The paints, each also a player's name on the HUD.
enum class PaintColor : uint8_t { Red, Blue, Green, Yellow, Count };

/**
 * @brief Every paint.
 *
 * A player is given the first in this order that nobody shoots.
 */
inline constexpr PaintColor PAINTS[] = {
    PaintColor::Red, PaintColor::Blue, PaintColor::Green, PaintColor::Yellow,
};
static_assert(std::size(PAINTS) == static_cast<size_t>(PaintColor::Count), "PAINTS holds every paint");

/// A material for each paint: the jersey its player wears, the balls in their loader.
struct PaintMaterials {
    Engine::AssetRef<Engine::MaterialAsset> red;
    Engine::AssetRef<Engine::MaterialAsset> blue;
    Engine::AssetRef<Engine::MaterialAsset> green;
    Engine::AssetRef<Engine::MaterialAsset> yellow;

    /// The material for @p paint.
    const Engine::AssetRef<Engine::MaterialAsset>& of(PaintColor paint) const {
        const Engine::AssetRef<Engine::MaterialAsset>* each[] = {&red, &blue, &green, &yellow};
        return *each[static_cast<size_t>(paint) % std::size(each)];
    }
};

/// What each paint looks like.
struct Palette {
    glm::vec3      red    = {0.8f, 0.05f, 0.04f};
    glm::vec3      blue   = {0.04f, 0.2f, 0.85f};
    glm::vec3      green  = {0.1f, 0.62f, 0.07f};
    glm::vec3      yellow = {0.95f, 0.68f, 0.03f};
    PaintMaterials jerseys;
    PaintMaterials balls;

    /// @p paint, opaque.
    glm::vec4 of(PaintColor paint) const {
        const glm::vec3 each[] = {red, blue, green, yellow};
        return glm::vec4(each[static_cast<size_t>(paint) % std::size(each)], 1.0f);
    }
};

/// Whether a player is in play, out, or back in and not to be hit yet.
enum class PlayerState : uint8_t { Playing, Out, Protected, Count };

/**
 * @brief A player in the yard.
 *
 * Only the server writes it.
 */
struct Player {
    PaintColor  paint     = PaintColor::Red;
    PlayerState state     = PlayerState::Playing;
    double      stateEnds = 0.0;
    PaintColor  paintedBy = PaintColor::Red;
    uint32_t    points    = 0;
    uint32_t    hits      = 0;
    uint32_t    taken     = 0;
    uint32_t    outs      = 0;
    uint32_t    roundWins = 0;
};

/**
 * @brief The paint a player carries.
 *
 * Its own end predicts it, so the Marker changes it in fixed ticks only, from the command; the server's pod box and a return correct it.
 */
struct Ammo {
    int    hopper     = 0;
    int    pods       = 0;
    double reloadEnds = 0.0;
    double nextShot   = 0.0;
};

/// One ball, as it left: the arc it flies.
struct Shot {
    glm::vec3 from     = {0.0f, 0.0f, 0.0f};
    glm::vec3 velocity = {0.0f, 0.0f, 0.0f};

    /// Where the ball is @p seconds after it left, falling by @p gravity.
    glm::vec3 at(float seconds, const glm::vec3& gravity) const {
        return from + velocity * seconds + 0.5f * gravity * seconds * seconds;
    }
};

/**
 * @brief What a ball struck, when, and where on it, in the frame of what it struck.
 *
 * Also an event: the server emits it as a ball strikes anything, and offline this end does.
 */
struct Strike {
    uint32_t         ball    = 0;
    Engine::EntityId struck;
    float            seconds = 0.0f;
    glm::vec3        point   = {0.0f, 0.0f, 0.0f};
    glm::vec3        normal  = {0.0f, 0.0f, 0.0f};
};

/// The balls a player's marker fired, and what they struck that moves, as the server says.
struct Shots {
    static constexpr size_t KEPT = 4;  ///< The latest each list holds. An end that looks after more than these shows only these.

    uint32_t            count = 0;
    std::vector<Shot>   latest;
    std::vector<Strike> strikes;

    /// Put @p one first in @p list, which is one of these two, and drop the oldest past KEPT.
    template<typename T>
    static void keep(std::vector<T>& list, const T& one) {
        list.insert(list.begin(), one);
        if (list.size() > KEPT) list.pop_back();
    }
};

/// The part of a player the player sees from, and where a ball starts.
inline constexpr std::string_view EYE = "Eye";

/// The part of a marker, held or in view, that a ball is shown to leave from.
inline constexpr std::string_view MUZZLE = "Muzzle";

/// The yard's spawn points are the children of the entity so named.
inline constexpr std::string_view SPAWN_POINTS = "Spawn Points";

/// The spawn point farthest from every player but @p leaving, such as the one who spawns there; none when the yard has none.
inline std::optional<Engine::Transform> farthestSpawn(Engine::Scene& scene, Engine::EntityId leaving = {}) {
    std::optional<Engine::Transform> best;
    float most = -1.0f;
    const Engine::EntityId points = Engine::findNamed(scene, SPAWN_POINTS);
    Engine::HierarchyOperations::forEachChild(scene, points, [&](Engine::EntityId point) {
        const glm::mat4 world = Engine::HierarchyOperations::computeWorldMatrix(scene, point);
        const glm::vec3 place(world[3]);
        float room = std::numeric_limits<float>::max();
        scene.forEach<Player, Engine::Transform>([&](Engine::EntityId one, Player&, Engine::Transform& at) {
            if (one != leaving) room = std::min(room, glm::distance(at.position, place));
        });
        if (room <= most) return;
        most = room;
        best = Engine::Transform{place, Engine::Math::worldRotationOf(world)};
    });
    return best;
}

/// What the server keeps of a player while they stay, as a round's restart spawns every player anew.
struct Kept {
    PaintColor       paint     = PaintColor::Red;
    uint32_t         roundWins = 0;
    Engine::EntityId entity;  ///< Theirs in this round's world.
};

/**
 * @brief What a player sends the server to change their paint.
 *
 * Their Runner takes it there unless another player shoots it.
 */
struct AskPaint {
    PaintColor paint = PaintColor::Red;
};

/// The server's record of every player, by their number, carried through each round's restart (BehaviorBase::carried).
using Roster = std::map<Engine::PlayerId, Kept>;

/// Whether a player in the yard shoots @p paint.
inline bool isWorn(Engine::Scene& scene, PaintColor paint) {
    bool worn = false;
    scene.forEach<Player>([&](Engine::EntityId, Player& player) { worn = worn || player.paint == paint; });
    return worn;
}

} // namespace Paintball

VKM_ENUM_NAMES(::Paintball::PaintColor, "Red", "Blue", "Green", "Yellow")
VKM_ENUM_NAMES(::Paintball::PlayerState, "Playing", "Out", "Protected")

VKM_REFLECT_BEGIN(::Paintball::PaintMaterials)
    VKM_F(red, "The red player's")
    VKM_F(blue, "The blue player's")
    VKM_F(green, "The green player's")
    VKM_F(yellow, "The yellow player's")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Palette)
    VKM_F(red, "The red paint")
    VKM_F(blue, "The blue paint")
    VKM_F(green, "The green paint")
    VKM_F(yellow, "The yellow paint")
    VKM_F(jerseys, "The jersey of each paint, on the body and on the arms in view")
    VKM_F(balls, "The balls of each paint, in the loader")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Player)
    VKM_F(paint, "The paint they shoot, and their name")
    VKM_F(state, "Playing, out, or back in and not to be hit")
    VKM_F(stateEnds, "When Out or Protected ends, in world seconds")
    VKM_F(paintedBy, "Whose ball struck them last")
    VKM_F(points, "Times they put another out this round, by the last hit")
    VKM_F(hits, "Balls of theirs that counted this round")
    VKM_F(taken, "Balls that counted on them since they came in")
    VKM_F(outs, "Times they were put out this round")
    VKM_F(roundWins, "Rounds they won since they joined")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Ammo)
    VKM_F(hopper, "Balls in the hopper")
    VKM_F(pods, "Balls in the pods")
    VKM_F(reloadEnds, "When the reload running ends, in world seconds; 0 for none")
    VKM_F(nextShot, "When the marker fires again, in world seconds")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Shot)
    VKM_F(from, "Where it left: the shooter's eye")
    VKM_F(velocity, "How it left, m/s")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Strike)
    VKM_F(ball, "Which of its shooter's balls it was, from 1")
    VKM_F(struck, "What it struck")
    VKM_F(seconds, "When, in seconds after it left")
    VKM_F(point, "Where on it")
    VKM_F(normal, "Out of the face it struck; zero for no paint")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::Shots)
    VKM_F(count, "Balls fired")
    VKM_F(latest, "The latest balls, newest first")
    VKM_F(strikes, "The latest strikes on what moves, newest first")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Paintball::AskPaint)
    VKM_F(paint)
VKM_REFLECT_END()
