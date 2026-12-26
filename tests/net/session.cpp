// A server and its clients in lockstep: joining, snapshots, prediction, faults and refusals.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_network/bit_stream.h"
#include "vkm_network/host.h"
#include "vkm_network/link.h"
#include "vkm_network/udp_socket.h"

#include "base/math/random.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/input_map.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "io/project/project.h"
#include "io/scene/prefab.h"
#include "net/net_client.h"
#include "net/net_game.h"
#include "net/net_server.h"
#include "net/latency/timing.h"
#include "net/replication/names.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"
#include "resource/resource_manager.h"
#include "system/animation/animation_system.h"
#include "system/physics/drawn_ahead.h"

#include "harness/check.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Network;
using namespace Vkm::Platform;
namespace Physics = Vkm::Physics;

namespace {

EntityId characterIn(Scene& scene) {
    EntityId found;
    scene.forEach<CharacterController>([&](EntityId id, CharacterController&) { if (!found) found = id; });
    return found;
}

int childrenOf(Scene& scene, EntityId parent) {
    int count = 0;
    HierarchyOperations::forEachChild(scene, parent, [&](EntityId) { ++count; });
    return count;
}

EntityId sameSlot(Scene& scene, EntityId id) { return scene.liveAt(id.slot()); }

// Below the root of a prefab that the scene places, where the server never tells of it.
EntityId addPlacedCrate(Scene& scene, const glm::vec3& at) {
    const EntityId root = scene.createEntity();
    scene.add(root, Transform{});
    scene.add(root, PrefabInstance{});
    const EntityId crate = addCrate(scene, at);
    HierarchyOperations::setParent(scene, crate, root);
    return crate;
}

constexpr float CARRIED = 0.5f * Quantize::POSITION_STEP + 1e-4f;  ///< Each axis of a body at rest, against the server's: half a step, and what the float grid adds.

constexpr float PREDICTED = 2.0f * CARRIED;  ///< The same of the client's own character, which a replay can have started from a rounded answer too.

const float TURNED = 2.0f * glm::root_three<float>() * glm::one_over_root_two<float>()
    / static_cast<float>((1u << (Quantize::ROTATION_BITS - 1u)) - 1u) + 1e-5f;  ///< The most a body at rest is turned from the server's: 2 sqrt(3) steps of the wire's three smallest parts (vkmNetwork's bound), and what the float grid adds.

// In radians.
float turnBetween(const glm::quat& a, const glm::quat& b) {
    const glm::dquat apart = glm::conjugate(glm::dquat(a)) * glm::dquat(b);
    return static_cast<float>(2.0 * std::atan2(glm::length(glm::dvec3(apart.x, apart.y, apart.z)), std::abs(apart.w)));
}

// Part of the world that the end loads, so the server names it by its slot.
EntityId addEye(Game& game) {
    Scene& scene = game.scene();
    const EntityId eye = scene.createEntity();
    Transform standing;
    standing.position = {0.0f, 5.0f, 10.0f};
    scene.add(eye, standing);
    scene.add(eye, Camera{});
    game.engine().net().setWorld(1, scene);
    return eye;
}

const std::string STALLS  = "stalls.example";
const std::string NOWHERE = "nowhere.example:port";  ///< Refused as it is read, so no test asks the network.

constexpr int LOOKUP_FRAMES = 20000;  ///< Of a millisecond at the least, for an address that another thread finds.

// Lets that thread run between two frames.
void giveWay() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

// The project that Game::join plays in a Match, for a test that changes it.
Project playedProject() {
    Project project;
    project.tickRate = TICK_RATE;
    return project;
}

} // namespace

TEST("a change on the server reaches the client, and bodies at rest cost a packet nothing") {
    Match match;
    std::vector<size_t> down;  // The size of each datagram from the server, in order.
    Relay relay(match.port, [&](size_t, bool up, std::vector<uint8_t>& bytes) {
        if (!up) down.push_back(bytes.size());
        return true;
    });

    const auto largest = [&](int last) { return *std::max_element(down.end() - last, down.end()); };
    size_t atRest = 0, moving = 0, joining = 0, without = 0;
    glm::vec3 seen(0.0f);
    match.play(300, [&](int frame) {
        Scene& server = match.server.scene();
        if (frame == 30) joining = *std::max_element(down.begin(), down.end());
        if (frame == 120) {
            atRest = largest(20);
            Transform& crate = server.get<Transform>(match.crates[1]);
            crate.position.y += 3.0f;
            Rigidbody::wake(bodyOf(server, match.crates[1]));
        }
        if (frame == 125) moving = largest(5);
        if (frame == 200) {
            seen = positionOf(match.client.scene(), sameSlot(match.client.scene(), match.crates[1]));
            CHECK_NEAR(seen, positionOf(server, match.crates[1]), CARRIED);
            for (const EntityId crate : match.crates) server.destroyEntity(crate);
        }
        if (frame == 300) without = largest(20);
    }, &relay);

    CHECK(atRest == without);
    CHECK(moving > atRest);
    // Joining sends every body.
    CHECK(joining > moving);
}

TEST("a client that joins sees the server's whole world as it stands, and is given a character of its own in it") {
    Match match;
    // About the vertical, so that a crate stays at rest on the floor.
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::quat turnedBefore = glm::angleAxis(0.7f, up);
    const glm::quat turnedAfter  = glm::angleAxis(-1.9f, up);
    EntityId added;
    match.play(190, [&](int frame) {
        Scene& server = match.server.scene();
        if (frame == 10) {
            server.get<Transform>(match.crates[0]).position.z = -8.0f;
            server.get<Transform>(match.crates[0]).rotation   = turnedBefore;
            added = addCrate(server, {5.0f, 0.5f, 5.0f});
            server.destroyEntity(match.crates[2]);
        }
        if (frame == 60) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame == 100) server.get<Transform>(match.crates[1]).rotation = turnedAfter;
        if (frame < 190) return;
        Scene& client = match.client.scene();
        CHECK(match.clientNet().role() == NetRole::Client);
        CHECK(match.clientNet().isPlaying());
        CHECK(match.serverNet().playerCount() == 1);
        const EntityId mine = match.clientNet().localEntity();
        REQUIRE(mine);
        CHECK(sameSlot(server, mine) == match.walkers[0]);
        CHECK(match.serverNet().isDriven(match.walkers[0]));
        CHECK(match.clientNet().isMine(mine));
        CHECK(!match.serverNet().isMine(match.walkers[0]));
        CHECK_NEAR(positionOf(client, mine), positionOf(server, match.walkers[0]), PREDICTED);

        REQUIRE(turnBetween(server.get<Transform>(match.crates[0]).rotation, turnedBefore) <= TURNED);
        REQUIRE(turnBetween(server.get<Transform>(match.crates[1]).rotation, turnedAfter) <= TURNED);
        CHECK_NEAR(positionOf(server, match.crates[0]).z, -8.0f, CARRIED);
        for (const EntityId crate : {match.crates[0], match.crates[1], added}) {
            const Transform& there = server.get<Transform>(crate);
            const Transform& here  = client.get<Transform>(sameSlot(client, crate));
            CHECK_NEAR(here.position, there.position, CARRIED);
            CHECK(turnBetween(here.rotation, there.rotation) <= TURNED);
        }
        CHECK(!client.isAlive(sameSlot(client, match.crates[2])));
        int crates = 0;
        client.forEach<Rigidbody>([&](EntityId id, Rigidbody& body) {
            crates += body.motion == Physics::Motion::Dynamic && !client.has<CharacterController>(id);
        });
        CHECK(crates == 3);
    }, nullptr, false);
}

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace TestGame {

struct Health {
    int      points = 100;
    float    armor  = 0.0f;
    EntityId healer{};
};

} // namespace TestGame

using TestGame::Health;

VKM_REFLECT_BEGIN(::TestGame::Health)
    VKM_F(points)
    VKM_F(armor)
    VKM_F(healer)
VKM_REFLECT_END()

TEST("a component that a game replicates travels, and an entity in it is the client's own copy of that one") {
    NetSchema::replicate<Health>();
    Match match;
    Scene& server = match.server.scene();
    server.add(match.crates[0], Health{42, 0.5f, match.crates[1]});

    match.play(60, [&](int frame) {
        if (frame != 40) return;
        server.get<Health>(match.crates[0]).points = 7;
        server.get<Health>(match.crates[0]).healer = match.crates[2];
    });

    Scene& client = match.client.scene();
    const Health* copy = client.tryGet<Health>(sameSlot(client, match.crates[0]));
    REQUIRE(copy);
    CHECK(copy->points == 7);
    CHECK_NEAR(copy->armor, 0.5f, 0.01f);
    CHECK(copy->healer == sameSlot(client, match.crates[2]));
}

TEST("a server tells a client that joins its whole world, and what takes the slots of half of it at once, the player's own entity too, while its time stands and while it runs, over a link that loses") {
    registerEngineNetTypes();
    NetSchema::replicate<Health>();
    Game host, guest;
    Scene& world = host.scene();
    // More than one datagram holds.
    std::vector<EntityId> things;
    for (int i = 0; i < 200; ++i) {
        things.push_back(world.createEntity());
        world.add(things.back(), Transform{glm::vec3(0.1f * static_cast<float>(i), 0.0f, 0.0f)});
    }

    NetGame game;
    game.tickRate = TICK_RATE;
    game.maxLag   = Project{}.maxLag;
    NetSession::SpawnPlayer   spawn   = [&](Scene&, ResourceManager&, PlayerId) { return things.back(); };
    NetSession::DespawnPlayer despawn = [](Scene&, ResourceManager&, PlayerId, EntityId) {};
    NetServer server(game, 1, spawn, despawn);
    NetNames  names;
    NetClient client(game, names);
    REQUIRE(server.open(0));
    Relay relay(server.localPort(), [](size_t index, bool, std::vector<uint8_t>&) { return index % 3 != 2; });
    REQUIRE(client.open(relay.address()));

    uint32_t tick = 7;
    // What the client has wrong after a second in which the server's time runs or stands.
    const auto wrongAfter = [&](bool stands) {
        constexpr float FRAME = 1.0f / TICK_RATE;
        for (int i = 0; i < static_cast<int>(TICK_RATE); ++i) {
            REQUIRE(client.receive(guest.scene(), guest.resources()));
            client.interpolate(guest.scene(), FRAME);
            client.send();
            relay.pump();
            server.receive(world, host.resources());
            server.send(world, stands ? tick : ++tick);
            relay.pump();
            client.advance(FRAME);
            server.advance(FRAME);
        }
        int wrong = client.localEntity() != names.find(guest.scene(), things.back().slot());
        for (const EntityId thing : things) {
            const EntityId copy = names.find(guest.scene(), thing.slot());
            const bool isHere   = copy && guest.scene().has<Health>(copy) == world.has<Health>(thing);
            wrong += !isHere || glm::distance(positionOf(guest.scene(), copy), positionOf(world, thing)) > CARRIED;
        }
        return wrong;
    };
    CHECK(wrongAfter(true) == 0);

    for (const bool stands : {true, false}) {
        // Others in the slots of half of them, whose ends are more than one snapshot says.
        std::vector<EntityId> old;
        for (size_t i = 1; i < things.size(); i += 2) {
            old.push_back(names.find(guest.scene(), things[i].slot()));
            const uint32_t slot = things[i].slot();
            world.destroyEntity(things[i]);
            things[i] = world.createEntity();
            REQUIRE(things[i].slot() == slot);
            world.add(things[i], Transform{glm::vec3(0.0f, 0.1f * static_cast<float>(i), 0.0f)});
            world.add(things[i], Health{});
        }
        REQUIRE(server.letDrive(1, things.back()));
        CHECK(wrongAfter(stands) == 0);
        for (const EntityId one : old) CHECK(!guest.scene().isAlive(one));
    }
}

TEST("whenever a server goes quiet its client has its world, after short lives over a link that loses, holds up, doubles and turns round") {
    NetSchema::replicate<Health>();
    Match match;
    std::vector<uint8_t> early[2];
    Relay relay(match.port, [&](size_t index, bool up, std::vector<uint8_t>& bytes) {
        if (index < 60) return true;
        // One packet comes in the place of the third after it, behind two that are newer.
        if (index % 13 == 4) early[up] = bytes;
        if (index % 13 == 4) return false;
        if (index % 13 == 7) bytes.swap(early[up]);
        return index % (up ? 5 : 3) != 0;
    }, 10);
    relay.duplicateUp(true);

    Vkm::Engine::Math::Rng random(5);
    std::vector<EntityId> guests;
    constexpr int ROUND = 2 * static_cast<int>(TICK_RATE);  // Half of it is quiet.
    constexpr float ABOVE = 3.0f;  // Of all else in the world.
    int rounds = 0;
    match.play(25 * ROUND, [&](int frame) {
        if (frame <= ROUND) return;
        Scene& server     = match.server.scene();
        const bool isBusy = frame % ROUND < ROUND / 2;
        relay.stall(isBusy && frame % 17 < 4);
        if (isBusy) {
            if (guests.size() < 5) {
                guests.push_back(server.createEntity());
                server.add(guests.back(), Transform{glm::vec3(static_cast<float>(random.nextInt(0, 9)), ABOVE, 0.0f)});
            }
            const auto picked = guests.begin() + random.nextInt(0, static_cast<int>(guests.size()) - 1);
            const int  what   = random.nextInt(0, 5);
            if (what == 0) {
                server.destroyEntity(*picked);
                guests.erase(picked);
            } else if (!server.has<Health>(*picked)) {
                server.add(*picked, Health{random.nextInt(0, 1), 0.0f});
            } else if (what < 3) {
                server.remove<Health>(*picked);
            } else {
                server.get<Health>(*picked).points = random.nextInt(0, 1);
            }
        }
        if (frame % ROUND != ROUND - 1) return;

        ++rounds;
        Scene& client = match.client.scene();
        REQUIRE(match.clientNet().isPlaying());
        size_t shown = 0;
        client.forEach<Transform>([&](EntityId, const Transform& at) { shown += std::abs(at.position.y - ABOVE) < CARRIED; });
        CHECK(shown == guests.size());
        for (const EntityId guest : guests) {
            const EntityId copy = sameSlot(client, guest);
            REQUIRE(client.isAlive(copy));
            CHECK_NEAR(positionOf(client, copy), positionOf(server, guest), CARRIED);
            const Health* theirs = server.tryGet<Health>(guest);
            const Health* ours   = client.tryGet<Health>(copy);
            CHECK((theirs != nullptr) == (ours != nullptr));
            if (theirs && ours) CHECK(theirs->points == ours->points);
        }
    }, &relay);
    CHECK(rounds > 20);
}

TEST("a NetLocal entity, a static body, a camera and a screen stay off the wire") {
    Match match;
    Scene& server = match.server.scene();
    // Part of the world that each end loads, so the server names them by their slots.
    std::vector<EntityId> local, still, eyes, screens;
    for (Game* game : {&match.server, &match.client}) {
        Scene& scene = game->scene();
        const EntityId spinner = addCrate(scene, {8.0f, 3.0f, 0.0f});
        bodyOf(scene, spinner).gravityScale = 0.0f;
        scene.add(spinner, NetLocal{});
        local.push_back(spinner);
        still.push_back(addBody(scene, {-8.0f, 1.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static));
        screens.push_back(scene.createEntity());
        scene.add(screens.back(), UICanvas{});
        scene.add(screens.back(), Transform{}).position.y = 5.0f;
        eyes.push_back(addEye(*game));
    }

    const glm::quat turned = Math::fromYawPitch(glm::radians(60.0f), glm::radians(-10.0f));
    match.play(60, [&](int frame) {
        Scene& client = match.client.scene();
        if (frame == 20) {
            for (const EntityId one : {local[0], still[0], eyes[0], screens[0]}) server.get<Transform>(one).position.y = 9.0f;
            client.get<Transform>(eyes[1]).rotation = turned;
        }
        if (frame < 60) return;
        REQUIRE(match.clientNet().isPlaying());
        CHECK(positionOf(client, local[1]).y == 3.0f);
        CHECK(positionOf(client, still[1]).y == 1.0f);
        CHECK(positionOf(client, eyes[1]).y == 5.0f);
        CHECK(positionOf(client, screens[1]).y == 5.0f);
        CHECK(client.get<Transform>(eyes[1]).rotation == turned);
        for (const EntityId one : {local[1], still[1], eyes[1], screens[1]}) CHECK(match.clientNet().simulates(client, one));
        CHECK(!match.clientNet().simulates(client, sameSlot(client, match.crates[0])));
    });
}

TEST("a body the server makes static while it moves stands at every client where the server stopped it, and at a later joiner") {
    openProject();
    const auto addFloating = [](Scene& scene, const glm::vec3& at) {
        const EntityId crate = addCrate(scene, at);
        bodyOf(scene, crate).gravityScale = 0.0f;
        return crate;
    };
    {
        World author;
        const EntityId root = addFloating(author.scene, glm::vec3(0.0f));
        REQUIRE(Prefab::save(author.scene, root, "prefabs/thrown.json", author.resources));
    }
    // One of the world that each end loads, and one that the server spawns.
    std::vector<EntityId> thrown(1);
    Match match([&](Scene& scene) { thrown[0] = addFloating(scene, {8.0f, 3.0f, 0.0f}); });
    match.playTwo(160, [&](int frame) {
        Scene& server = match.server.scene();
        if (frame == 40) {
            Transform at;
            at.position = {12.0f, 3.0f, 0.0f};
            thrown.push_back(
                match.serverNet().instantiateShared(server, match.server.resources(), "prefabs/thrown.json", at)
            );
            for (const EntityId crate : thrown) bodyOf(server, crate).linearVelocity.z = -10.0f;
        }
        if (frame == 60) {
            for (const EntityId crate : thrown) bodyOf(server, crate).motion = Physics::Motion::Static;
        }
        if (frame < 160) return;
        for (const EntityId crate : thrown) {
            const glm::vec3 stopped = positionOf(server, crate);
            CHECK(stopped.z < -3.0f);
            for (Game* end : {&match.client, &match.second}) {
                CHECK_NEAR(positionOf(end->scene(), sameSlot(end->scene(), crate)), stopped, CARRIED);
            }
        }
    }, 100);
}

    EntityId falls, pushed;
    Match match([&](Scene& scene) {
        falls  = addPlacedCrate(scene, {8.0f, 3.0f, 0.0f});
        pushed = addPlacedCrate(scene, {-2.0f, 0.5f, from});
    });
    float pushedTo = 0.0f;
    match.play(240, [&](int frame) {
        Scene& client = match.client.scene();
        if (frame == 40) match.hold(Key::W);
        if (frame == 80) match.hold(Key::W, false);
        const float at = positionOf(client, sameSlot(client, crate)).z;
        // At rest again, and long after a lease would have ended.
        if (frame == 160) pushedTo = at;
        if (frame < 240) return;
        CHECK(from - pushedTo > 1.0f);
        CHECK_NEAR(at, pushedTo, 0.01f);
        REQUIRE(match.clientNet().isPlaying());
        }
    });
}

TEST("a kinematic part of a prefab that the server moves is drawn between ticks with the rest of it, and one that a client alone moves is drawn ahead") {
    const glm::vec3 at(8.0f, 3.0f, 0.0f);
    const float step = 0.05f;
    EntityId towed, own;
    Match match([&](Scene& scene) {
        towed = addPlacedCrate(scene, at);
        own   = addPlacedCrate(scene, at + glm::vec3(0.0f, 0.0f, 4.0f));
        for (const EntityId part : {towed, own}) bodyOf(scene, part).motion = Physics::Motion::Kinematic;
    });
    match.play(120, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId towedHere = sameSlot(client, towed);
        const EntityId ownHere   = sameSlot(client, own);
        if (frame < 120) {
            server.get<Transform>(HierarchyOperations::parentOf(server, towed)).position.x += step;
            client.get<Transform>(ownHere).position.x += step;
            return;
        }
        // Both go alike in the world, a step in each tick.
        for (const EntityId part : {towedHere, ownHere}) {
            CHECK_NEAR(bodyOf(client, part).linearVelocity.x, step * TICK_RATE, 0.5f);
        }

        const float from = positionOf(client, ownHere).x;
        const float tick = match.client.clock().fixedStep();
        DrawnAhead ahead;
        ahead.carry(client, match.clientNet(), 0.5f * tick, tick, {});
        CHECK_NEAR(positionOf(client, towedHere), at, 1e-4f);
        CHECK_NEAR(positionOf(client, ownHere).x - from, 0.5f * step, 1e-3f);
        ahead.putBack(client);
    });
}

TEST("a part that an Animation moves on what the server moves is drawn between ticks at a client too") {
    const float speed = 2.0f;
    EntityId towed;
    Match match([&](Scene& scene) { towed = addPlacedCrate(scene, {8.0f, 3.0f, 0.0f}); });
    EntityId fan;
    match.play(120, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId carrier = HierarchyOperations::parentOf(client, sameSlot(client, towed));
        if (frame < 120) server.get<Transform>(HierarchyOperations::parentOf(server, towed)).position.x += 0.05f;
        if (frame == 60) {
            Animation sliding;
            sliding.position.addKeyframe(0.0f, glm::vec3(0.0f));
            sliding.position.addKeyframe(10.0f, {10.0f * speed, 0.0f, 0.0f});
            fan = client.createEntity();
            client.add(fan, Transform{});
            client.add(fan, sliding);
            HierarchyOperations::setParent(client, fan, carrier);
        }
        if (frame < 120) return;
        REQUIRE(match.clientNet().isInterpolated(client, carrier));

        const Transform left = client.get<Transform>(fan);
        const float tick     = match.client.clock().fixedStep();
        std::vector<DrawnPose> animated;
        AnimationSystem::gatherDrawnPoses(client, match.clientNet(), 0.5f * tick, animated);
        DrawnAhead ahead;
        ahead.carry(client, match.clientNet(), 0.5f * tick, tick, animated);
        CHECK(left.position.x > 1.0f);
        CHECK_NEAR(client.get<Transform>(fan).position.x - left.position.x, 0.5f * tick * speed, 1e-4f);
        ahead.putBack(client);
        CHECK(client.get<Transform>(fan).position == left.position);
    });
}

TEST("a client moves its own character at once, and is put where the server says") {
    Match match;
    float movedBeforeAnswer = 0.0f;
    glm::vec3 corrected(0.0f);
    match.play(120, [&](int frame) {
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        if (frame == 40) match.hold(Key::D);
        if (frame == 42) movedBeforeAnswer = positionOf(client, mine).x - positionOf(
            match.server.scene(),
            characterIn(match.server.scene())
        ).x;
        if (frame == 60) match.hold(Key::D, false);
        if (frame == 80) {
            Scene& server = match.server.scene();
            server.get<Transform>(characterIn(server)).position = {3.0f, 0.9f, 6.0f};
        }
        if (frame == 120) corrected = positionOf(client, mine);
    });

    CHECK(movedBeforeAnswer > 0.005f);
    CHECK_NEAR(corrected, positionOf(match.server.scene(), characterIn(match.server.scene())), PREDICTED);
    CHECK_NEAR(corrected.z, 6.0f, 0.05f);
}

TEST("a client predicts the bodies its character pushes") {
    Match match;
    bool  leased = false;
    float ahead  = 0.0f;
    match.play(150, [&](int frame) {
        Scene& client = match.client.scene();
        if (frame == 40) {
            match.server.scene().get<Transform>(match.crates[0]).position = {-2.0f, 0.5f, -1.5f};
            bodyOf(match.server.scene(), match.crates[0]).mass = 0.5f;
        }
        if (frame == 80) match.hold(Key::W);
        const EntityId crate = sameSlot(client, match.crates[0]);
        if (frame >= 80) leased = leased || match.clientNet().simulates(client, crate);
        if (frame == 110) {
            ahead = positionOf(match.server.scene(), match.crates[0]).z - positionOf(client, crate).z;
        }
    });

    CHECK(leased);
    CHECK(ahead > 0.0f);
}

TEST("a ball that rolls as a player first touches it is drawn rolling on, and does not jump ahead by the lag") {
    const float speed = 3.0f, radius = 0.3f;
    const int lag = 5;  // In frames, each way.
    EntityId ball;
    Match match([&](Scene& scene) { ball = addBody(scene, {8.0f, radius, 0.0f}, capsule(radius, 0.0f)); });
    Relay relay(match.port, {}, 2 * 2 * lag);
    bool  leased = false;
    float drawn  = 0.0f, most = 0.0f;
    match.play(360, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        if (frame == 120) {
            Rigidbody& body = bodyOf(server, ball);
            server.get<Transform>(ball).position = {-0.5f, radius, 0.0f};
            body.linearVelocity  = {speed, 0.0f, 0.0f};
            body.angularVelocity = {0.0f, 0.0f, -speed / radius};
            body.angularDamping  = 0.0f;
        }
        if (frame == 140) match.hold(Key::D);
        const EntityId copy = sameSlot(client, ball);
        const float moved   = positionOf(client, copy).x - std::exchange(drawn, positionOf(client, copy).x);
        if (frame <= 160) return;
        leased = leased || match.clientNet().simulates(client, copy);
        most   = std::max(most, moved);
    }, &relay);

    std::printf("  at most %.3f m in a frame\n", most);
    CHECK(leased);
    // What it rolls while a command and its answer are on their way fades over many frames.
    const float step = speed / static_cast<float>(TICK_RATE);
    CHECK(most < step + 0.2f * 2.0f * static_cast<float>(lag) * step);
}

TEST("what the client does not own is drawn between two server poses, behind the server by its delay, also when every other snapshot is lost") {
    Match match;
    // The snapshots that this end hears name every second tick.
    Relay relay(match.port, [](size_t index, bool up, std::vector<uint8_t>&) { return up || index < 60 || index % 2 == 0; });
    std::vector<float> drawn;
    match.play(120, [&](int frame) {
        Scene& server = match.server.scene();
        if (frame == 30) bodyOf(server, match.crates[2]).motion = Physics::Motion::Kinematic;
        if (frame > 30) server.get<Transform>(match.crates[2]).position.x += 3.0f / TICK_RATE;
        if (frame > 70) drawn.push_back(
            positionOf(match.client.scene(), sameSlot(match.client.scene(), match.crates[2])).x
        );
    }, &relay);

    REQUIRE(drawn.size() > 10);
    for (size_t i = 1; i < drawn.size(); ++i) {
        CHECK_NEAR(drawn[i] - drawn[i - 1], 3.0f / TICK_RATE, Quantize::POSITION_STEP);
    }
    const float behind = NET_SNAPSHOTS_BEHIND * 3.0f / TICK_RATE;
    CHECK_NEAR(positionOf(match.server.scene(), match.crates[2]).x - drawn.back(), behind, CARRIED);
}

TEST("a client's tick clock runs fast while the server's queue of its commands runs short") {
    Match match;
    float most = 0.0f, servers = 0.0f;
    // Loses the client's commands for a while, so the server's queue runs empty.
    Relay relay(
        match.port,
        [](size_t index, bool up, std::vector<uint8_t>&) { return !(up && index >= 100 && index < 140); }
    );
    match.play(200, [&](int frame) {
        if (frame > 100) most = std::max(most, match.clientNet().pacing());
        if (frame > 100) servers = std::max(servers, match.serverNet().pacing());
    }, &relay);

    CHECK(most > 1.0f);
    CHECK(servers == 1.0f);
}

TEST("a character the server has lying, or sliding, lies or slides at a client too, its capsule as short") {
    Match match;
    bool prone = false, low = false, sliding = false;
    match.play(200, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId there = match.walkers[1];
        const EntityId here  = sameSlot(client, there);
        CharacterController& asked = server.get<CharacterController>(there);
        const CharacterController& seen = client.get<CharacterController>(here);
        if (frame == 30) {
            asked.canGoProne   = true;
            asked.canSlide     = true;
            asked.wantedStance = Stance::Prone;
            // A setting, which each end has from the scene file.
            client.get<CharacterController>(here).canSlide = true;
        }
        if (frame > 30 && frame < 90) {
            prone = prone || seen.stance == Stance::Prone;
            low   = low || client.get<Collider>(here).parts[0].halfHeight < 1e-4f;
        }
        if (frame == 90) {
            asked.wantedStance   = Stance::Crouched;
            asked.slideRequested = true;
            bodyOf(server, there).linearVelocity = {5.0f, 0.0f, 0.0f};
        }
        if (frame > 90) sliding = sliding || seen.sliding();
    });
    CHECK(prone);
    CHECK(low);
    CHECK(sliding);
}

TEST("a client that loads a world of its own plays it offline, whether it was in a game or had lost its server") {
    for (const bool lost : {false, true}) {
        std::printf("  lost: %d\n", lost);
        Match match;
        Relay relay(match.port);
        const int loads = lost ? 400 : 60;
        EntityId mine;
        match.play(loads + 60, [&](int frame) {
            Scene& client = match.client.scene();
            if (lost && frame == 30) relay.cut();
            if (frame == loads) {
                REQUIRE(match.clientNet().isPlaying() == !lost);
                REQUIRE(match.clientNet().isDisconnected() == lost);
                // As when a menu's Quit loads the menu.
                client.clear();
                addFloor(client);
                mine = addCrate(client, {0.0f, 5.0f, 0.0f});
            }
            if (frame < loads + 60) return;
            CHECK(positionOf(client, mine).y < 4.0f);
            CHECK(match.clientNet().isOffline());
            CHECK(match.clientNet().ending() == (lost ? NetEnd::ServerSilent : NetEnd::LeftForOwnWorld));
            CHECK(match.serverNet().playerCount() == 0);
        }, &relay);
    }
    CHECK(countInLog("not by the server") == 0);
}

TEST("a lost connection holds the client's world still and says what happened") {
    Match match;
    Relay relay(match.port);
    glm::vec3 heldAt(0.0f);
    EntityId mine;
    match.play(1200, [&](int frame) {
        if (frame == 30) mine = match.clientNet().localEntity();
        if (frame == 60) relay.cut();
        if (frame == 1100) heldAt = positionOf(match.client.scene(), mine);
        if (frame < 1200) return;
        CHECK(match.clientNet().isDisconnected());
        CHECK(match.clientNet().ending() == NetEnd::ServerSilent);
        CHECK(!match.clientNet().simulates(match.client.scene(), mine));
        CHECK(positionOf(match.client.scene(), mine) == heldAt);
        CHECK(match.serverNet().playerCount() == 0);
    }, &relay);
    CHECK(mine);
}

TEST("datagrams cut short stop neither the server nor its client") {
    // Cut behind the network library's header, the datagrams still reach the engine's decoders.
    Match match;
    Relay relay(match.port, [](size_t index, bool, std::vector<uint8_t>& bytes) {
        if (index % 11 == 3) bytes.resize(bytes.size() / 2);
        return true;
    });
    float walked = 0.0f;
    match.play(300, [&](int frame) {
        if (frame == 150) match.hold(Key::D);
        if (frame < 300) return;
        walked = positionOf(match.server.scene(), match.walkers[0]).x + 2.0f;
        CHECK(match.clientNet().isPlaying());
        CHECK(match.serverNet().playerCount() == 1);
    }, &relay);

    CHECK(walked > 2.0f);
}

namespace {

constexpr size_t KIND = UdpSocket::MAX_DATAGRAM - MAX_PAYLOAD;  ///< Where a datagram has the kind of its payload: the first byte after vkmNetwork's header.

} // namespace

TEST("a datagram that is cut short or makes no sense stops neither end, and nothing that it said is kept") {
    NetSchema::replicate<Health>();
    Match match([](Scene& scene) {
        // Past the characters in a snapshot's order.
        for (int i = 0; i < 4; ++i) addCrate(scene, {8.0f, 0.5f, -6.0f + 2.0f * static_cast<float>(i)});
        std::vector<EntityId> bodies;
        scene.forEach<Rigidbody>([&](EntityId id, const Rigidbody& body) {
            if (body.motion != Physics::Motion::Static) bodies.push_back(id);
        });
        for (const EntityId id : bodies) scene.add(id, Health{});
    });
    bool damaged = false;
    Relay relay(match.port, [&](size_t index, bool up, std::vector<uint8_t>& bytes) {
        // Once the client plays, three snapshots in eight come as a kind alone: their own, a world's and one that no build knows.
        constexpr NetMessage CLAIMED[] = {NetMessage::Snapshot, NetMessage::World, NetMessage::Count};
        if (index % 11 == 3) {
            bytes.resize(index % 2 == 0 ? bytes.size() / 2 : bytes.size() - 8);
        } else if (!up && index > 60 && index % 8 < std::size(CLAIMED) && bytes.size() > KIND) {
            bytes.resize(KIND + 1);
            bytes[KIND] = static_cast<uint8_t>(CLAIMED[index % 8]);
        } else {
            return true;
        }
        damaged = damaged || !up;
        return true;
    });
    int before = 0, looks = 0;
    match.play(300, [&](int frame) {
        match.server.scene().forEach<Health>([&](EntityId, Health& health) { health.points = frame; });
        Scene& client = match.client.scene();
        const int own = client.get<Health>(sameSlot(client, match.walkers[0])).points;
        const bool isDamaged = std::exchange(damaged, false);
        if (frame > 100 && isDamaged) {
            ++looks;
            CHECK(own == before);
        }
        before = own;
        if (frame == 150) match.hold(Key::D);
        if (frame < 300) return;
        CHECK(match.clientNet().isPlaying());
        CHECK(match.serverNet().playerCount() == 1);
        CHECK(own > 290);
        CHECK(positionOf(match.server.scene(), match.walkers[0]).x > 0.0f);
    }, &relay);

    CHECK(looks > 5);
    CHECK(countInLog("A snapshot did not decode") == 1);
    CHECK(countInLog("The name of the server's scene did not decode") == 1);
    CHECK(countInLog("A payload of the server's did not decode") == 1);
}

TEST("a join with another build of the game than the server's is refused, and the log says what differs") {
    struct Stranger {
        const char*              differsIn;
        uint32_t                 protocol;
        uint64_t                 world;
        uint32_t                 tickRate;
        const char*              version;
        const char*              action;
        std::vector<const char*> said;
    };
    // The server plays version '' with the actions of a Match in world 1.
    const Stranger strangers[] = {
        {"protocol",  NET_PROTOCOL + 1, 1, TICK_RATE, "",      nullptr, {"another protocol"}},
        {"world",     NET_PROTOCOL,     2, TICK_RATE, "",      nullptr, {"no scene file"}},
        {"tick rate", NET_PROTOCOL,     1, 30,        "",      nullptr, {"it ticks at 30 a second", "This end ticks at 30 a second"}},
        {"version",   NET_PROTOCOL,     1, TICK_RATE, "1.1.0", nullptr, {"it is not version ''", "This end plays version '1.1.0'"}},
        {"actions",   NET_PROTOCOL,     1, TICK_RATE, "",      "Fire",  {"it is not version ''"}},
    };
    for (const Stranger& stranger : strangers) {
        std::printf("  another %s\n", stranger.differsIn);
        Match match(stranger.world);
        Host other;
        Host::Event event;
        REQUIRE(other.open(0, stranger.protocol));
        Relay relay(stranger.protocol == NET_PROTOCOL ? match.port : other.localPort());
        relay.duplicateUp(true);
        if (stranger.action) match.client.engine().input().setActions({{stranger.action, {InputBinding::key(Key::F)}}});
        Project project = playedProject();
        project.tickRate = stranger.tickRate;
        project.version  = stranger.version;
        match.client.giveGame(project);

        const auto timesSaid = [&] {
            std::vector<int> times{countInLog("Refusing")};
            for (const char* text : stranger.said) times.push_back(countInLog(text));
            return times;
        };
        // Once each, however often the client asks.
        std::vector<int> expected = timesSaid();
        for (int& times : expected) ++times;
        REQUIRE(match.clientNet().connect(relay.address()));
        match.play(60, [&](int frame) {
            other.update(1.0f / static_cast<float>(TICK_RATE));
            while (other.poll(event)) {}
            if (frame < 60) return;
            CHECK(match.clientNet().isDisconnected());
            CHECK(match.clientNet().ending() == NetEnd::OtherBuild);
            CHECK(match.serverNet().playerCount() == 0);
        }, &relay, false);
        CHECK(timesSaid() == expected);
    }
}

TEST("a join past the last seat is refused as one to a full server, and whoever plays there plays on") {
    Match match;
    REQUIRE(match.server.serve(match.port, 1, TICK_RATE));
    match.playTwo(120, [&](int frame) {
        if (frame < 120) return;
        CHECK(match.serverNet().playerCount() == 1);
        CHECK(match.clientNet().isPlaying());
        CHECK(match.second.engine().net().isDisconnected());
        CHECK(match.second.engine().net().ending() == NetEnd::Full);
    }, 60);
}

TEST("a join by a name whose lookup stalls holds up neither the frame nor a worker of the pool") {
    Game game;
    NetGame played;
    played.tickRate = TICK_RATE;
    played.maxLag   = Project{}.maxLag;
    NetNames names;
    NetClient client(played, names);
    const HeldWorkers held;
    // A REQUIRE that ends the test destroys this promise first, which lets the lookup return.
    std::promise<void> answer;
    const auto entered = std::make_shared<std::promise<void>>();
    std::future<void> looking = entered->get_future();
    client.lookUp(STALLS, [entered, answered = answer.get_future().share()] {
        entered->set_value();
        answered.wait();
        return Address{};
    });

    REQUIRE(looking.wait_for(std::chrono::seconds(20)) == std::future_status::ready);
    CHECK(client.receive(game.scene(), game.resources()));
    CHECK(!client.isPlaying());
    CHECK(client.describe() == "looking up " + STALLS);
    answer.set_value();
}

TEST("a join by a name plays at the project's port once the server is found, and one that finds none is refused") {
    Match match;
    NetSession& net = match.clientNet();
    Project served  = playedProject();
    served.netPort = match.port;
    match.client.giveGame(served);

    CHECK(!net.connect(Address{}));
    CHECK(net.isOffline());
    CHECK(net.ending() == NetEnd::NoAddress);
    CHECK(countInLog("Cannot join") == 1);

    REQUIRE(net.connect(NOWHERE));
    CHECK(net.role() == NetRole::Client);
    bool refused = false;
    const int playsAt = match.playUntil(LOOKUP_FRAMES, [&](int) {
        giveWay();
        if (!refused && net.isDisconnected()) {
            refused = true;
            CHECK(net.ending() == NetEnd::NoAddress);
            CHECK(countInLog("Cannot join " + NOWHERE) == 1);
            REQUIRE(net.connect("127.0.0.1"));
        }
        return refused && net.isPlaying();
    }, nullptr, false);
    CHECK(playsAt > 0);
}

TEST("a join that the game gives nothing is declined from the world's first tick on, and goes on asking before") {
    registerEngineNetTypes();
    Game host, guest;
    NetGame game;
    game.tickRate  = TICK_RATE;
    game.maxLag    = Project{}.maxLag;
    game.worldPath = "scenes/menu.json";
    NetSession::SpawnPlayer   spawn   = [](Scene&, ResourceManager&, PlayerId) { return EntityId{}; };
    NetSession::DespawnPlayer despawn = [](Scene&, ResourceManager&, PlayerId, EntityId) {};
    NetServer server(game, 1, spawn, despawn);
    REQUIRE(server.open(0));
    NetNames names;

    // Whether a client that asks to join still does after a second.
    const auto stillAsks = [&](NetClient& client) {
        constexpr float FRAME = 1.0f / TICK_RATE;
        for (int i = 0; i < static_cast<int>(TICK_RATE); ++i) {
            if (!client.receive(guest.scene(), guest.resources())) return false;
            server.receive(host.scene(), host.resources());
            client.advance(FRAME);
            server.advance(FRAME);
        }
        return true;
    };
    NetClient first(game, names);
    REQUIRE(first.open(loopback(server.localPort())));
    CHECK(stillAsks(first));
    server.beginTick(1);
    CHECK(!stillAsks(first));
    CHECK(first.ending() == NetEnd::Declined);

    server.changeWorld(host.scene(), host.resources());
    NetClient second(game, names);
    REQUIRE(second.open(loopback(server.localPort())));
    CHECK(stillAsks(second));
}

TEST("a server that serves again seats its players from number one again") {
    Match match;
    PlayerId first = NO_PLAYER, again = NO_PLAYER;
    match.play(140, [&](int frame) {
        if (frame == 40) first = match.clientNet().localPlayer();
        if (frame == 50) REQUIRE(match.server.serve(match.port, 4, TICK_RATE));
        if (frame == 60) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame == 140) again = match.clientNet().localPlayer();
    });
    CHECK(first == 1);
    CHECK(again == 1);
}

TEST("a change of scene asks for each player's character in the order they joined, and lets only the one go who gets none there") {
TEST("a client that joins again is seated afresh, and as the first player where the server serves again") {
    Match match;
    std::vector<PlayerId> asked;
    match.serverNet().onSpawn(
        [&](Scene&, ResourceManager&, PlayerId id) {
            asked.push_back(id);
            const bool isFirstThere = asked.size() == 3;
            return isFirstThere ? EntityId{} : match.walkers[id - 1];
        },
        {}
    );
    match.playTwo(21, [&](int frame) {
        if (frame == 20) {
            CHECK(asked == std::vector<PlayerId>{1, 2});
            match.server.scene().clear();
            match.lay(match.server, 1);
            match.serverNet().setWorld(1, match.server.scene(), "scenes/next.json");
        }
        if (frame < 21) return;
        CHECK(match.serverNet().playerCount() == 1);
        CHECK(match.serverNet().playerOf(match.walkers[1]) == 2);
    }, 1);
    CHECK(asked == std::vector<PlayerId>{1, 2, 1, 2});
}

    Match match;
    match.play(240, [&](int frame) {
        if (frame == 60) match.clientNet().close();
        if (frame == 100) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame == 150) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame != 140 && frame != 240) return;
        CHECK(match.serverNet().playerCount() == 1);
        CHECK(match.clientNet().isPlaying());
        CHECK(match.clientNet().localEntity());
        CHECK(match.clientNet().localPlayer() == (frame == 140 ? 2 : 1));
        if (frame == 140) REQUIRE(match.server.serve(match.port, 4, TICK_RATE));
    });
}

TEST("Rewind puts the other players back where the shooter saw them, for one query") {
    Match match;
    float present = 0.0f, rewound = 0.0f, after = 0.0f, onClient = 0.0f, onClientRewound = 0.0f;
    match.playTwo(120, [&](int frame) {
        if (frame == 30) match.hold(Key::W, true, &match.second);
        if (frame < 120) return;
        NetSession& net = match.serverNet();
        Scene& scene = match.server.scene();
        const EntityId shooter = sameSlot(scene, match.clientNet().localEntity());
        const EntityId target  = sameSlot(scene, match.second.engine().net().localEntity());
        REQUIRE(shooter == match.walkers[0]);
        REQUIRE(target == match.walkers[1]);
        present = positionOf(scene, target).z;
        const glm::vec3 shooterAt = positionOf(scene, shooter);
        {
            NetSession::Rewind back(net, scene, shooter);
            rewound = positionOf(scene, target).z;
            CHECK(positionOf(scene, shooter) == shooterAt);
        }
        after = positionOf(scene, target).z;
        Scene& client = match.client.scene();
        const EntityId theirs = sameSlot(client, target);
        onClient = positionOf(client, theirs).z;
        {
            NetSession::Rewind back(match.clientNet(), client, match.clientNet().localEntity());
            onClientRewound = positionOf(client, theirs).z;
        }

        // The next character in its slot is judged where it is.
        scene.destroyEntity(target);
        const EntityId next = addWalker(scene, {5.0f, 0.0f, 0.0f});
        REQUIRE(next.slot() == target.slot());
        REQUIRE(net.letDrive(2, next));
        NetSession::Rewind back(net, scene, shooter);
        CHECK(positionOf(scene, next).x == 5.0f);
    }, 1);

    // It walked toward -Z, so a few ticks ago it was further back.
    CHECK(present < -1.0f);
    CHECK(rewound > present + 0.05f);
    CHECK(after == present);
    CHECK(onClientRewound == onClient);
}

TEST("shared spawns, many in one frame, build the prefab on the server and every client, a later joiner too") {
    openProject();
    {
        World author;
        const EntityId root = addCrate(author.scene, {0.0f, 0.0f, 0.0f});
        const EntityId lid  = addBody(
            author.scene,
            {0.0f, 0.6f, 0.0f},
            box({0.5f, 0.1f, 0.5f}),
            Physics::Motion::Kinematic
        );
        HierarchyOperations::setParent(author.scene, lid, root);
        REQUIRE(Prefab::save(author.scene, root, "prefabs/chest.json", author.resources));
    }
    Match match;
    std::vector<EntityId> spawned;
    match.playTwo(160, [&](int frame) {
        if (frame == 40) {
            Transform at;
            for (int i = 0; i < 20; ++i) {
                at.position = {6.0f + 2.0f * (i % 5), 2.0f, 6.0f + 2.0f * (i / 5)};
                spawned.push_back(match.serverNet().instantiateShared(
                    match.server.scene(),
                    match.server.resources(),
                    "prefabs/chest.json",
                    at
                ));
                REQUIRE(spawned.back());
            }
            CHECK(!match.clientNet().instantiateShared(
                match.client.scene(),
                match.client.resources(),
                "prefabs/chest.json",
                at
            ));
            CHECK(
                !match.serverNet().instantiateShared(
                    match.server.scene(),
                    match.server.resources(),
                    "../outside.json",
                    at
                )
            );
        }
        if (frame < 160) return;
        for (Game* end : {&match.client, &match.second}) {
            REQUIRE(end->engine().net().isPlaying());
            Scene& scene = end->scene();
            for (const EntityId chest : spawned) {
                const EntityId copy = sameSlot(scene, chest);
                REQUIRE(scene.isAlive(copy));
                CHECK(scene.has<Collider>(copy));
                CHECK(childrenOf(scene, copy) == 1);
                CHECK_NEAR(positionOf(scene, copy), positionOf(match.server.scene(), chest), CARRIED);
            }
        }
    }, 100);
}

TEST("a component that the server took off a spawned prefab is off at every client from the frame it is built in, at a later joiner, and at one that hears of the root only then") {
    openProject();
    {
        World author;
        for (const Physics::Motion motion : {Physics::Motion::Dynamic, Physics::Motion::Static}) {
            const EntityId root = addBody(author.scene, glm::vec3(0.0f), box(glm::vec3(0.5f)), motion);
            author.scene.add(root, CharacterController{});
            const char* file = motion == Physics::Motion::Dynamic ? "prefabs/crate.json" : "prefabs/post.json";
            REQUIRE(Prefab::save(author.scene, root, file, author.resources));
        }
        const EntityId chest = addCrate(author.scene, glm::vec3(0.0f));
        const EntityId lid   = addBody(author.scene, {0.0f, 0.6f, 0.0f}, box({0.5f, 0.1f, 0.5f}), Physics::Motion::Kinematic);
        HierarchyOperations::setParent(author.scene, lid, chest);
        REQUIRE(Prefab::save(author.scene, chest, "prefabs/chest.json", author.resources));
    }
    Match match;
    std::vector<EntityId> spawned;
    match.playTwo(180, [&](int frame) {
        Scene& server = match.server.scene();
        const auto spawnBy = [&](Game& game, const char* prefab, float x, float z) {
            Transform at;
            at.position = {x, 2.0f, z};
            return game.engine().net().instantiateShared(game.scene(), game.resources(), prefab, at);
        };
        if (frame == 40) {
            for (int i = 0; i < 20; ++i) {
                spawned.push_back(spawnBy(match.server, "prefabs/crate.json", 2.0f * static_cast<float>(i % 5), 6.0f + 2.0f * static_cast<float>(i / 5)));
                if (i % 2 == 0) server.remove<CharacterController>(spawned.back());
            }
            spawned.push_back(spawnBy(match.server, "prefabs/post.json", -4.0f, 10.0f));
            spawned.push_back(spawnBy(match.server, "prefabs/post.json", -6.0f, 10.0f));
            spawned.push_back(spawnBy(match.server, "prefabs/chest.json", -8.0f, 10.0f));
            for (const EntityId one : spawned) REQUIRE(one);
            CHECK(!spawnBy(match.client, "prefabs/chest.json", -10.0f, 10.0f));
            CHECK(!spawnBy(match.server, "../outside.json", -10.0f, 10.0f));
        }
        if (frame == 60) {
            server.remove<CharacterController>(spawned[1]);
            // Nothing is said of a body that cannot move.
            server.remove<CharacterController>(spawned[20]);
        }
        if (frame == 80) {
            for (const size_t post : {20u, 21u}) bodyOf(server, spawned[post]).motion = Physics::Motion::Dynamic;
        }
        for (Game* end : {&match.client, &match.second}) {
            for (size_t i = 0; i < spawned.size() && i < 20; i += 2) {
                const EntityId copy = sameSlot(end->scene(), spawned[i]);
                if (end->scene().has<PrefabInstance>(copy)) CHECK(!end->scene().has<CharacterController>(copy));
            }
        }
        if (frame < 180) return;
        CHECK(childrenOf(server, spawned.back()) == 1);
        for (Game* end : {&match.client, &match.second}) {
            Scene& scene = end->scene();
            for (const EntityId one : spawned) {
                const EntityId copy = sameSlot(scene, one);
                REQUIRE(scene.isAlive(copy));
                CHECK(scene.has<Collider>(copy));
                CHECK(childrenOf(scene, copy) == childrenOf(server, one));
                CHECK_NEAR(positionOf(scene, copy), positionOf(server, one), CARRIED);
                CHECK(scene.has<CharacterController>(copy) == server.has<CharacterController>(one));
            }
        }
    }, 100);
}

TEST("a client drives the character that the server spawns from a prefab at once, and keeps its own entities") {
    openProject();
    {
        World author;
        const EntityId walker = addWalker(author.scene, glm::vec3(0.0f));
        const EntityId hat    = author.scene.createEntity();
        author.scene.add(hat, Transform{});
        HierarchyOperations::setParent(author.scene, hat, walker);
        REQUIRE(Prefab::save(author.scene, walker, "prefabs/player.json", author.resources));
    }
    for (const bool hasOwn : {false, true}) {
        std::printf("  has its own: %d\n", hasOwn);
        NetSchema::clear();
        Match match;
        // Or the client would say that it has none.
        addEye(match.server);
        addEye(match.client);
        std::vector<EntityId> own;
        for (int i = 0; hasOwn && i < 4; ++i) own.push_back(addCrate(match.client.scene(), {8.0f + 2.0f * static_cast<float>(i), 0.5f, 9.0f}));
        NetSession& net = match.serverNet();
        EntityId theirs, added;
        net.onSpawn([&](Scene& scene, ResourceManager& resources, PlayerId) {
            Transform at;
            at.position = {0.0f, 0.9f, 4.0f};
            theirs      = net.instantiateShared(scene, resources, "prefabs/player.json", at);
            return theirs;
        });
        match.play(90, [&](int frame) {
            Scene& server = match.server.scene();
            Scene& client = match.client.scene();
            const EntityId mine = match.clientNet().localEntity();
            if (frame == 30) match.hold(Key::D);
            if (frame == 32) {
                REQUIRE(client.has<PrefabInstance>(mine));
                CHECK(positionOf(client, mine).x > positionOf(server, theirs).x + 0.005f);
            }
            if (frame == 45) match.hold(Key::D, false);
            if (frame == 50) added = addCrate(server, {4.0f, 0.5f, 9.0f});
            if (frame < 90) return;
            REQUIRE(mine);
            CHECK(childrenOf(client, mine) == 1);
            CHECK(positionOf(client, mine).x > 0.1f);
            CHECK_NEAR(positionOf(client, mine), positionOf(server, theirs), PREDICTED);
            int shown = 0;
            client.forEach<Rigidbody>([&](EntityId id, Rigidbody&) { shown += std::fabs(positionOf(client, id).x - 4.0f) < 0.01f; });
            CHECK(shown == 1);

            CHECK((mine.slot() != theirs.slot()) == hasOwn);
            CHECK((Prefab::builtSlotsOf(client, mine) != Prefab::builtSlotsOf(server, theirs)) == hasOwn);
            if (!hasOwn) return;
            // The client's own stand in the slots that the server gave the character, its hat and the new crate.
            REQUIRE(own[0].slot() == theirs.slot());
            REQUIRE(own[2].slot() == added.slot());
            for (size_t i = 0; i < own.size(); ++i) {
                REQUIRE(client.isAlive(own[i]));
                CHECK(match.clientNet().simulates(client, own[i]));
                CHECK_NEAR(positionOf(client, own[i]).x, 8.0f + 2.0f * static_cast<float>(i), 0.01f);
            }
        });
    }
    CHECK(logText().empty());
}
