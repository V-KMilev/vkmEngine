// How a session answers when it is offline, where the same game code must work as online.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "vkm_network/link.h"

#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "net/net_events.h"
#include "net/replication/silence.h"
#include "net/wire/codecs.h"
#include "net/wire/schema.h"

#include "harness/check.h"
#include "harness/match.h"
#include "harness/scratch.h"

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

TEST_WITH_INFO_LOG("offline, the game's spawn seats one player, who drives what it is let and says what it would online") {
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

    const std::vector<uint8_t> choice = {7, 1, 2};
    const std::vector<uint8_t> big(Vkm::Network::MAX_MESSAGE_BYTES + 1, 1);
    // Nobody is seated before the world first moves.
    CHECK(net.sendMessage(choice.data(), choice.size()));
    float left = 0.0f;
    game.run(120, [&](int frame) {
        if (frame == 1) {
            const size_t before = heard.size();
            CHECK(net.sendMessage(choice.data(), choice.size()));
            CHECK(net.sendMessage(big.data(), Vkm::Network::MAX_MESSAGE_BYTES));
            CHECK(!net.sendMessage(big.data(), big.size()));
            CHECK(!net.sendMessage(big.data(), 0));
            // It comes back at the next flush, as a server hears one.
            CHECK(heard.size() == before);
        }
        if (frame == 30) {
            CHECK(net.localEntity() == mine);
            CHECK(net.localPlayer() == FIRST_PLAYER);
            CHECK(net.playerOf(mine) == FIRST_PLAYER);
            CHECK(net.playerOf(other) == NO_PLAYER);
            CHECK(net.playerCount() == 1u);
            CHECK(net.isMine(mine));
            CHECK(!net.isMine(other));
            left = positionOf(scene, mine).x;
            CHECK(left > -3.5f);
            CHECK_NEAR(positionOf(scene, other).x, -4.0f, 0.01f);

            CHECK(!net.letDrive(2, other));
            REQUIRE(net.letDrive(FIRST_PLAYER, other));
            CHECK(net.isMine(other));
            CHECK(!net.isMine(mine));
            // What is left of the tick was for the one before.
            CHECK(net.commandFor(other).axis == InputCommand{}.axis);
        }
        if (frame == 60) {
            CHECK(positionOf(scene, other).x > -3.5f);
            scene.destroyEntity(other);
        }
        if (frame == 90) {
            CHECK(!net.localEntity());
            CHECK(net.localPlayer() == FIRST_PLAYER);
            CHECK(net.playerCount() == 1u);
            // Not everything is the player's, as where no player is seated.
            CHECK(!net.isMine(mine));
            CHECK_NEAR(positionOf(scene, mine).x, left, 0.5f);
            REQUIRE(net.letDrive(FIRST_PLAYER, mine));
        }
    });

    CHECK(seated == std::vector<PlayerId>{FIRST_PLAYER});
    CHECK(positionOf(scene, mine).x > left + 1.0f);
    CHECK(countInLog("Player 1's entity is gone") == 1);
    REQUIRE(heard.size() == 3u);
    CHECK(heard[0].player == NO_PLAYER);
    CHECK(!heard[0].entity);
    CHECK(heard[0].bytes == choice);
    CHECK(heard[1].player == FIRST_PLAYER);
    CHECK(heard[1].entity == mine);
    CHECK(heard[1].bytes == choice);
    CHECK(heard[2].bytes.size() == Vkm::Network::MAX_MESSAGE_BYTES);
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
            CHECK(id == FIRST_PLAYER);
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
        if (frame == 20) REQUIRE(game.serve(0, 4, TICK_RATE));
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
    CHECK(said[0].source.find("'Switch'") == 0);
    CHECK(said[0].message.find("SharedCount") != std::string::npos);
    CHECK(said[0].message.find(explain(NetSilence::StaticBody).label) != std::string::npos);
}
