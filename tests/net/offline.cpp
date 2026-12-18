// How a session answers when it is offline, where the same game code must work as online.

#include <cstdint>
#include <string>
#include <vector>

#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "net/net_events.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/schema.h"

#include "harness/check.h"
#include "harness/match.h"

namespace OfflinePlay {

struct SharedCount {
    uint32_t count = 0;
};

} // namespace OfflinePlay

VKM_REFLECT_BEGIN(::OfflinePlay::SharedCount)
    VKM_F(count)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

TEST("offline, the game's spawn seats one player as the world first moves, and only that player's character is its own") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    // Side by side, so the one that walks never pushes the other.
    const EntityId other = addWalker(scene, {-4.0f, 0.0f, 3.0f});
    const EntityId mine  = addWalker(scene, {-4.0f, 0.0f, 0.0f});
    bindKeys(game.engine().input());
    NetSession& net = game.engine().net();
    std::vector<PlayerId> seated;
    net.onSpawn(
        [&](Scene&, ResourceManager&, PlayerId id) {
            seated.push_back(id);
            return mine;
        },
        {}
    );
    std::vector<PlayerMessageEvent> heard;
    game.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent& said) {
        heard.push_back(said);
    });
    game.engine().device().setKey(Vkm::Platform::Key::D, true);

    const uint8_t choice[] = {7};
    game.run(30, [&](int frame) {
        if (frame == 1) CHECK(net.sendMessage(choice, sizeof choice));
        if (frame < 30) return;
        CHECK(net.localEntity() == mine);
        CHECK(net.localPlayer() == OFFLINE_PLAYER);
        CHECK(net.playerCount() == 1u);
        CHECK(net.isMine(mine));
        CHECK(!net.isMine(other));
    });

    CHECK(seated == std::vector<PlayerId>{OFFLINE_PLAYER});
    CHECK(positionOf(scene, mine).x > -3.5f);
    CHECK_NEAR(positionOf(scene, other).x, -4.0f, 0.01f);
    REQUIRE(heard.size() == 1u);
    CHECK(heard[0].player == OFFLINE_PLAYER);
    CHECK(heard[0].entity == mine);
}

TEST("offline, the player is seated again in a world that replaced its own, and leaves through the game's despawn when a session opens") {
    Game game;
    Scene& scene = game.scene();
    addFloor(scene);
    EntityId walker = addWalker(scene, {0.0f, 0.0f, 0.0f});
    NetSession& net = game.engine().net();
    int seated = 0;
    std::vector<EntityId> left;
    net.onSpawn(
        [&](Scene&, ResourceManager&, PlayerId) {
            ++seated;
            return walker;
        },
        [&](Scene&, ResourceManager&, PlayerId id, EntityId entity) {
            CHECK(id == OFFLINE_PLAYER);
            left.push_back(entity);
        }
    );

    game.run(40, [&](int frame) {
        // As when a level loads.
        if (frame == 10) {
            scene.clear();
            addFloor(scene);
            walker = addWalker(scene, {1.0f, 0.0f, 0.0f});
        }
        if (frame == 15) CHECK(net.localEntity() == walker);
        // As when a player joins from a menu.
        if (frame == 20) REQUIRE(game.host(0, 4, TICK_RATE));
        if (frame == 25) {
            CHECK(!net.localEntity());
            CHECK(!net.isMine(walker));
            net.close();
        }
        if (frame == 40) CHECK(net.localEntity() == walker);
    });

    // The first character went with its world. The second left when the session opened, and was seated again.
    CHECK(seated == 3);
    CHECK(left == std::vector<EntityId>{walker});
}

TEST("a world that stands seats no player, as an editor's does while it is edited") {
    Game game;
    const EntityId walker = addWalker(game.scene(), {0.0f, 0.0f, 0.0f});
    int seated = 0;
    game.engine().net().onSpawn(
        [&](Scene&, ResourceManager&, PlayerId) {
            ++seated;
            return walker;
        },
        {}
    );

    game.run(10, {}, 0);

    CHECK(seated == 0);
    CHECK(game.engine().net().isMine(walker));
}

TEST("a component the game replicates, on an entity off the wire, is reported once, naming the entity and why, and the engine's own are not") {
    registerEngineNetTypes();
    NetSchema::replicate<OfflinePlay::SharedCount>();
    Game game;
    Scene& scene = game.scene();
    // The engine's own types on a static floor stay off the wire on purpose.
    addFloor(scene);
    const EntityId crate = addCrate(scene, {0.0f, 0.5f, 0.0f});
    scene.add(crate, OfflinePlay::SharedCount{});

    game.run(20, [&](int frame) {
        if (frame != 5) return;
        // Added during play to a body that cannot move.
        const EntityId button = addBody(
            scene,
            {3.0f, 0.5f, 0.0f},
            box(glm::vec3(0.5f)),
            Physics::Motion::Static
        );
        scene.add(button, makeName("Switch"));
        scene.add(button, OfflinePlay::SharedCount{});
    });

    std::vector<EngineErrorLog::Entry> said;
    for (const EngineErrorLog::Entry& entry : game.engine().errors().entries()) {
        if (entry.category == "Network") said.push_back(entry);
    }
    REQUIRE(said.size() == 1u);
    CHECK(said[0].repeatCount == 1u);
    CHECK(said[0].source == "Switch");
    CHECK(said[0].message.find("SharedCount") != std::string::npos);
    CHECK(said[0].message.find(explain(NetSilence::StaticBody).label) != std::string::npos);
}
