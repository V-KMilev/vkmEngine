// The module's entries: who a player is, and what of theirs the wire carries. The behaviors register through their VKM_BEHAVIOR blocks.
#include <optional>

#include "ecs/component/scene/transform.h"
#include "net/wire/schema.h"
#include "resource/resource_manager.h"
#include "system/script/behavior_api.h"

#include "match.h"
#include "paint.h"
#include "pod_box.h"
#include "runner.h"

using namespace Vkm::Engine;

VKM_GAME_MODULE()

namespace {

constexpr const char* PLAYER = "prefabs/player.json";

} // namespace

VKM_MODULE_ENTRY
void vkmSetupNetwork(GamePlayers& players) {
    NetSchema::replicate<Paintball::Player>();
    NetSchema::replicate<Paintball::Ammo>(NetSchema::Predicted);
    NetSchema::replicate<Paintball::Shots>();
    NetSchema::replicate<Paintball::Round>();
    NetSchema::replicate<Paintball::Pickup>();
    NetSchema::replicate<Paintball::Moves>(NetSchema::Predicted);

    // Offline the same spawn seats this end's player.
    players.onSpawn(
        [&players](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
            const std::optional<Transform> at = Paintball::farthestSpawn(scene);
            const EntityId player = at ? players.instantiateShared(scene, resources, PLAYER, *at) : EntityId{};
            if (!player) return player;
            // The paint they had last round unless another player shoots it, else the first nobody shoots.
            Paintball::Kept& kept = players.carried<Paintball::Roster>()[id];
            for (const Paintball::PaintColor paint : Paintball::PAINTS) {
                if (Paintball::isWorn(scene, kept.paint)) kept.paint = paint;
            }
            kept.entity = player;
            Paintball::Player joined;
            joined.paint     = kept.paint;
            joined.roundWins = kept.roundWins;
            scene.add(player, joined);
            scene.add(player, Paintball::Shots{});
            return player;
        },
        [&players](Scene& scene, ResourceManager&, PlayerId id, EntityId player) {
            players.carried<Paintball::Roster>().erase(id);
            if (player) scene.destroyEntity(player);
        }
    );
}
