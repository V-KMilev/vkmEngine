// What a server's snapshot says of a world, and what the client makes of it.

#include <cstdint>
#include <vector>

#include "base/container/slot_allocator.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/scene/transform.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/wire/codecs.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "vkm_network/bit_stream.h"

#include "harness/check.h"
#include "harness/rig.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("an inactive ragdoll's bones stay off the wire, and an active one's go on it") {
    Game game;
    Scene& scene = game.scene();
    const SkeletonHandle rig = addRig(game.resources());
    const EntityId walker = addCharacter(scene, rig, addTurn(game.resources(), "test:turn", 0.0f, 90.0f));
    REQUIRE(buildRagdoll(scene, walker, game.resources().get(rig)) == 2);

    registerEngineNetTypes();
    const int transform = NetSchema::indexOf("Transform");
    REQUIRE(transform >= 0);

    for (const bool active : {false, true}) {
        scene.get<Ragdoll>(walker).active = active;
        NetSilenceMap silence;
        silence.build(scene);
        NetBaseline told(1);
        std::vector<uint8_t> bytes;
        const NetBudget budget;
        Vkm::Network::BitWriter out(bytes, budget.bytes);
        writeSnapshot(scene, silence, 1, budget, told, out);
        told.confirm(1);

        CHECK(told.find(walker, static_cast<uint32_t>(transform)) != nullptr);
        for (const RagdollBone& bone : scene.get<Ragdoll>(walker).bones) {
            CHECK((told.find(bone.body, static_cast<uint32_t>(transform)) != nullptr) == active);
        }
    }
}

TEST("the highest slot an end makes reaches the other alone, across the widest gap a snapshot writes, and leaves it when destroyed") {
    registerEngineNetTypes();
    Game server;
    Game client;
    Scene& world = server.scene();
    const EntityId highest = world.createEntityAt(SlotAllocator::MAX_CLAIMED_INDEX);
    REQUIRE(highest);
    Transform at;
    at.position = {1.0f, 2.0f, 3.0f};
    world.add(highest, at);

    // Send a snapshot to the client and confirm it, as an acknowledgement would.
    NetBaseline told(1);
    NetNames names;
    std::vector<EntityId> lost;
    const auto send = [&](uint16_t sequence) {
        NetSilenceMap silence;
        silence.build(world);
        std::vector<uint8_t> bytes;
        const NetBudget budget;
        Vkm::Network::BitWriter out(bytes, budget.bytes);
        writeSnapshot(world, silence, sequence, budget, told, out);
        told.confirm(sequence);
        Vkm::Network::BitReader in(bytes.data(), bytes.size());
        return readSnapshot(client.scene(), in, names, nullptr, &lost);
    };

    REQUIRE(send(1));
    const EntityId made = names.find(client.scene(), SlotAllocator::MAX_CLAIMED_INDEX);
    REQUIRE(made);
    CHECK_NEAR(client.scene().get<Transform>(made).position, at.position, Quantize::POSITION_STEP);

    world.destroyEntity(highest);
    REQUIRE(send(2));
    CHECK(lost == std::vector<EntityId>{made});
    CHECK(!client.scene().isAlive(made));
}

TEST("a snapshot is waited for until as many newer ones have gone as the session reaches back, and then what it said is said again") {
    registerEngineNetTypes();
    Game server;
    Scene& world = server.scene();
    const auto transform = static_cast<uint32_t>(NetSchema::indexOf("Transform"));
    constexpr uint32_t REACH = 4;
    for (const uint32_t newer : {REACH - 1, REACH}) {
        const EntityId body = world.createEntity();
        world.add(body, Transform{});
        NetBaseline told(REACH);
        const auto send = [&](uint16_t sequence) {
            NetSilenceMap silence;
            silence.build(world);
            std::vector<uint8_t> bytes;
            const NetBudget budget;
            Vkm::Network::BitWriter out(bytes, budget.bytes);
            return writeSnapshot(world, silence, sequence, budget, told, out).entitiesWritten;
        };
        REQUIRE(send(1) > 0);
        // The newer ones are all acknowledged, and name the body no more.
        world.destroyEntity(body);
        for (uint32_t i = 1; i <= newer; ++i) {
            send(static_cast<uint16_t>(1 + i));
            told.confirm(static_cast<uint16_t>(1 + i));
        }
        told.confirm(1);
        CHECK((told.find(body, transform) != nullptr) == (newer < REACH));
    }
}
