// The module's entries: who a player is, and what of theirs the wire carries. The behaviors register through their VKM_BEHAVIOR blocks.
#include <limits>
#include <optional>

#include "system/script/behavior_api.h"

#include "paint.h"

using namespace Vkm::Engine;

VKM_GAME_MODULE()

namespace {

// The yard's spawn points are the children of the entity so named.
constexpr std::string_view SPAWN_POINTS = "Spawn Points";

constexpr const char* PLAYER = "prefabs/player.json";

std::optional<Transform> freeSpawnPoint(Scene& scene) {
    const EntityId points = findNamed(scene, SPAWN_POINTS);
    std::optional<Transform> best;
    float roomiest = -1.0f;
    HierarchyOperations::forEachChild(scene, points, [&](EntityId point) {
        const glm::mat4 world = HierarchyOperations::computeWorldMatrix(scene, point);
        float room = std::numeric_limits<float>::max();
        scene.forEach<Paintball::Score, Transform>([&](EntityId, Paintball::Score&, Transform& player) {
            room = std::min(room, glm::distance(player.position, glm::vec3(world[3])));
        });
        if (room <= roomiest) return;
        roomiest       = room;
        best           = Transform{};
        best->position = world[3];
        best->rotation = Math::worldRotationOf(world);
    });
    return best;
}

} // namespace

VKM_MODULE_ENTRY
void vkmSetupNetwork(GamePlayers& players) {
    NetSchema::replicate<Paintball::Score>();
    NetSchema::replicate<Paintball::Paint>();

    // Offline the same spawn seats this end's player.
    players.onSpawn(
        [&players](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
            const std::optional<Transform> at = freeSpawnPoint(scene);
            const EntityId player = at ? players.spawn(scene, resources, PLAYER, *at) : EntityId{};
            if (!player) return player;
            const Paintball::PaintColor paint = Paintball::paintFor(scene, id);
            Paintball::keptPaints()[id] = paint;
            scene.add(player, Paintball::Paint{paint});
            scene.add(player, Paintball::Score{});
            return player;
        },
        [](Scene& scene, ResourceManager&, PlayerId id, EntityId player) {
            Paintball::keptPaints().erase(id);
            scene.destroyEntity(player);
        }
    );
}
