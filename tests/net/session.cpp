// A server and its clients in lockstep: joining, snapshots, prediction, faults and refusals.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/scene/prefab.h"
#include "net/message_bodies.h"
#include "net/net_client.h"
#include "net/net_events.h"
#include "net/net_game.h"
#include "net/net_server.h"
#include "net/latency/timing.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/collider_fit.h"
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

float carried(float value) {
    std::vector<uint8_t> bytes;
    BitWriter out(bytes, sizeof(value));
    Quantize::writePosition(out, value);
    BitReader in(bytes.data(), bytes.size());
    return Quantize::readPosition(in);
}

// At this height, the wire's position of a crate is inside the ground and not above it, so the client's copy stays asleep.
EntityId layGround(Match& match) {
    const float top = carried(2.5f) - 0.5f + 0.25f * Quantize::POSITION_STEP;
    Transform placed;
    placed.position = {0.0f, 0.0f, 60.0f};
    EntityId ground;
    for (Game* game : {&match.server, &match.client}) {
        ground = addTerrain(game->scene(), game->resources(), top, placed);
        for (int i = 0; i < 2; ++i) {
            const glm::vec3 over(4.0f * i, top + 0.51f, 0.0f);
            game->scene().get<Transform>(match.crates[i]).position = placed.position + over;
        }
        game->engine().net().setWorld(1, game->scene());
    }
    return ground;
}

void raiseGround(Game& game, EntityId ground, size_t points = SIZE_MAX) {
    const TerrainHandle handle  = game.scene().get<Terrain>(sameSlot(game.scene(), ground)).terrain;
    std::vector<float>& heights = game.resources().edit(handle).heights;
    for (size_t k = 0; k < std::min(points, heights.size()); ++k) heights[k] += 0.3f;
    game.resources().commit(handle);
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

TEST("each end runs one tick a frame from the first on, though the triangles of a collider are built off the frame") {
    Match match;
    for (Game* end : {&match.server, &match.client}) {
        Collider rock;
        rock.parts.clear();
        const MeshHandle mesh = end->resources().add(engineShape(EngineShapes::SPHERE), "test:rock");
        REQUIRE(addMeshCollider(end->resources(), rock, mesh) > 0u);
        end->scene().add(end->scene().createEntity(), std::move(rock));
    }
    match.play(10, [&](int frame) {
        CHECK(match.server.clock().tick() == static_cast<uint32_t>(frame));
        CHECK(match.client.clock().tick() == static_cast<uint32_t>(frame));
    });
}

TEST("a client joins, is given its character and sees the server's world") {
    Match match;
    // Moved after both ends loaded the world, so only the server tells the client.
    match.server.scene().get<Transform>(match.crates[1]).position.z = 4.0f;
    match.play(60, [&](int frame) {
        if (frame < 60) return;
        CHECK(match.clientNet().role() == NetRole::Client);
        CHECK(match.clientNet().isPlaying());
        CHECK(match.serverNet().playerCount() == 1);
        const EntityId mine = match.clientNet().localEntity();
        REQUIRE(mine);
        const EntityId theirs = sameSlot(match.server.scene(), mine);
        CHECK(theirs == match.walkers[0]);
        CHECK(match.serverNet().isDriven(theirs));
        CHECK(match.clientNet().isMine(mine));
        CHECK(!match.serverNet().isMine(theirs));
        CHECK_NEAR(positionOf(match.client.scene(), mine), positionOf(match.server.scene(), theirs), PREDICTED);
        for (const EntityId crate : match.crates) {
            CHECK_NEAR(
                positionOf(match.client.scene(), sameSlot(match.client.scene(), crate)),
                positionOf(match.server.scene(), crate),
                CARRIED
            );
        }
    });
}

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

TEST("a body the server turned before its client joined, or turns in play, is turned alike on the client") {
    Match match;
    // About the vertical, so each stays at rest on the floor. The first after both ends loaded the world, so only the server tells the client.
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const std::pair<EntityId, glm::quat> turns[] = {
        {match.crates[0], glm::angleAxis(0.7f, up)},
        {match.crates[1], glm::angleAxis(-1.9f, up)},
    };
    Scene& server = match.server.scene();
    server.get<Transform>(turns[0].first).rotation = turns[0].second;
    match.play(150, [&](int frame) {
        if (frame == 60) server.get<Transform>(turns[1].first).rotation = turns[1].second;
        if (frame < 150) return;
        Scene& client = match.client.scene();
        for (const auto& [crate, turn] : turns) {
            const glm::quat held = server.get<Transform>(crate).rotation;
            REQUIRE(turnBetween(held, turn) <= TURNED);
            CHECK(turnBetween(client.get<Transform>(sameSlot(client, crate)).rotation, held) <= TURNED);
        }
    });
}

TEST_WITH_INFO_LOG("a slot the server names where this end's own entity stands is made elsewhere, said once a session") {
    Scene scene;
    NetNames names;
    names.adoptWorld(scene);
    // Entities of the client's own, in the slots that the server names next.
    const EntityId mine  = scene.createEntityAt(7);
    const EntityId other = scene.createEntityAt(8);
    const EntityId seven = names.claim(scene, 7);
    const EntityId eight = names.claim(scene, 8);
    CHECK((seven && seven != mine && eight && eight != other));
    CHECK(names.claim(scene, 7) == seven);
    CHECK(countInLog("is made at slot") == 1);

    names.adoptWorld(scene);
    const EntityId later = scene.createEntityAt(20);
    CHECK(names.claim(scene, 20) != later);
    CHECK(countInLog("is made at slot") == 2);

    // A session in the same world logs it again, also when the last one had no entity left at its end.
    names.forget(scene, 20);
    names.endSession();
    names.sweepEnded(scene);
    CHECK(names.claim(scene, 20) != later);
    CHECK(countInLog("is made at slot") == 3);
}

TEST("a late joiner gets the whole world as it stands") {
    Match match;
    EntityId added;
    // The client joins at frame 60, after the server has moved one crate, destroyed one and created one.
    match.play(150, [&](int frame) {
        Scene& server = match.server.scene();
        if (frame == 10) {
            server.get<Transform>(match.crates[0]).position.z = -8.0f;
            added = addCrate(server, {5.0f, 0.5f, 5.0f});
            server.destroyEntity(match.crates[2]);
        }
        if (frame == 60) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame < 150) return;
        Scene& client = match.client.scene();
        REQUIRE(match.clientNet().isPlaying());
        CHECK_NEAR(positionOf(client, sameSlot(client, match.crates[0])).z, -8.0f, CARRIED);
        CHECK(!client.isAlive(sameSlot(client, match.crates[2])));
        CHECK_NEAR(positionOf(client, sameSlot(client, added)), positionOf(server, added), CARRIED);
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
    int   points = 100;
    float armor  = 0.0f;
};

struct Leash {
    EntityId to;
};

struct Ledger {
    std::string first;
    std::string second;
    std::string third;
};

} // namespace TestGame

using TestGame::Health;
using TestGame::Leash;
using TestGame::Ledger;

VKM_REFLECT_BEGIN(::TestGame::Health)
    VKM_F(points)
    VKM_F(armor)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::TestGame::Leash)
    VKM_F(to)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::TestGame::Ledger)
    VKM_F(first)
    VKM_F(second)
    VKM_F(third)
VKM_REFLECT_END()

TEST("a project's component replicated by NetSchema::replicate travels") {
    NetSchema::replicate<Health>();
    Match match;
    match.server.scene().add(match.crates[0], Health{42, 0.5f});

    match.play(60, [&](int frame) {
        if (frame == 40) match.server.scene().get<Health>(match.crates[0]).points = 7;
    });

    const Health* copy = match.client.scene().tryGet<Health>(sameSlot(match.client.scene(), match.crates[0]));
    REQUIRE(copy);
    CHECK(copy->points == 7);
    CHECK_NEAR(copy->armor, 0.5f, 0.01f);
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

TEST("a project's component naming an entity travels, naming the client's entity for the server's") {
    NetSchema::replicate<Leash>();
    Match match;
    Scene& server = match.server.scene();
    server.add(match.crates[0], Leash{match.crates[1]});

    match.play(60, [&](int frame) {
        if (frame == 40) server.get<Leash>(match.crates[0]).to = match.crates[2];
    });

    Scene& client     = match.client.scene();
    const Leash* copy = client.tryGet<Leash>(sameSlot(client, match.crates[0]));
    REQUIRE(copy);
    CHECK(copy->to == sameSlot(client, match.crates[2]));
}

TEST("a component that fills the room one may take on the wire travels, and one a byte larger does not and is said once, however many rounds and players") {
    NetSchema::replicate<Ledger>();
    Match match;
    const std::string first(MAX_LIST_ELEMENTS, 'x');
    // Each of the three strings has a byte of length before it.
    const std::string second(MAX_COMPONENT_BYTES - 3 - first.size(), 'x');
    Scene& server = match.server.scene();
    server.add(match.crates[0], Ledger{first, second, ""});
    for (int i = 1; i < 3; ++i) server.add(match.crates[i], Ledger{first, second, "x"});
    match.playTwo(60, {}, 1);

    for (Game* game : {&match.client, &match.second}) {
        Scene& scene = game->scene();
        const Ledger* fits = scene.tryGet<Ledger>(sameSlot(scene, match.crates[0]));
        REQUIRE(fits);
        CHECK(fits->second == second);
        CHECK(!scene.has<Ledger>(sameSlot(scene, match.crates[1])));
    }
    CHECK(countInLog("'Ledger'") == 1);
}

TEST("a NetLocal entity and a static body stay off the wire") {
    Match match;
    Scene& server = match.server.scene();
    // Part of the world that each end loads, so the server names both by their slots.
    std::vector<EntityId> local, still;
    for (Game* game : {&match.server, &match.client}) {
        Scene& scene = game->scene();
        const EntityId spinner = addCrate(scene, {8.0f, 3.0f, 0.0f});
        bodyOf(scene, spinner).gravityScale = 0.0f;
        scene.add(spinner, NetLocal{});
        local.push_back(spinner);
        still.push_back(addBody(scene, {-8.0f, 1.0f, 0.0f}, box(glm::vec3(0.5f)), Physics::Motion::Static));
        game->engine().net().setWorld(1, scene);
    }

    match.play(60, [&](int frame) {
        if (frame == 20) {
            server.get<Transform>(local[0]).position.y = 9.0f;
            server.get<Transform>(still[0]).position.y = 9.0f;
        }
        if (frame < 60) return;
        Scene& client = match.client.scene();
        REQUIRE(match.clientNet().isPlaying());
        CHECK(positionOf(client, local[1]).y == 3.0f);
        CHECK(positionOf(client, still[1]).y == 1.0f);
        CHECK(match.clientNet().simulates(client, local[1]));
        CHECK(match.clientNet().simulates(client, still[1]));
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

TEST("a body inside a prefab placed in the scene falls at a client too, as the server never tells of it") {
    EntityId crate;
    Match match([&](Scene& scene) { crate = addPlacedCrate(scene, {8.0f, 3.0f, 0.0f}); });
    match.play(120, [&](int frame) {
        if (frame < 120) return;
        REQUIRE(match.clientNet().isPlaying());
        for (Game* end : {&match.server, &match.client}) {
            CHECK_NEAR(positionOf(end->scene(), sameSlot(end->scene(), crate)).y, 0.5f, 0.02f);
        }
    });
}

TEST("a body inside a placed prefab stays where a client's character pushed it") {
    const float from = -1.5f;
    EntityId crate;
    Match match([&](Scene& scene) { crate = addPlacedCrate(scene, {-2.0f, 0.5f, from}); });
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

TEST("a camera stays off the wire: a client keeps the turn it gave its own, and the server moving its camera moves none of a client's") {
    Match match;
    const EntityId eyes[] = {addEye(match.server), addEye(match.client)};

    const glm::quat turned = Math::fromYawPitch(glm::radians(60.0f), glm::radians(-10.0f));
    match.play(60, [&](int frame) {
        if (frame == 20) {
            match.server.scene().get<Transform>(eyes[0]).position.y = 9.0f;
            match.client.scene().get<Transform>(eyes[1]).rotation   = turned;
        }
        if (frame < 60) return;
        Scene& client = match.client.scene();
        REQUIRE(match.clientNet().isPlaying());
        CHECK(positionOf(client, eyes[1]).y == 5.0f);
        CHECK(client.get<Transform>(eyes[1]).rotation == turned);
        CHECK(match.clientNet().simulates(client, eyes[1]));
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

TEST("a session closed while a correction is drawn takes the correction back off the picture") {
    Match match;
    glm::vec3 drawn(0.0f), standing(0.0f), told(0.0f);
    EntityId mine;
    match.play(70, [&](int frame) {
        Scene& client = match.client.scene();
        if (frame == 30) mine = match.clientNet().localEntity();
        // The client's simulation jumps there at once, and its picture eases across.
        if (frame == 40) match.server.scene().get<Transform>(match.walkers[0]).position.z += 1.0f;
        // Closed while the picture still has most of the meter to go.
        if (frame == 43) {
            drawn = positionOf(client, mine);
            match.clientNet().close();
        }
        if (frame < 70) return;
        standing = positionOf(client, mine);
        told     = positionOf(match.server.scene(), match.walkers[0]);
    });
    REQUIRE(mine);
    CHECK(std::fabs(standing.z - drawn.z) > 0.3f);
    CHECK_NEAR(standing, told, PREDICTED);
}

TEST("a correction a client draws closes the same share in the same time at any frame rate") {
    // The share of the first drawn offset that is left a fifth of a second after the server moved the character by a meter.
    const auto owedLater = [](int ticks) {
        Match match;
        match.ticks = ticks;
        const int moved = 40 / ticks;
        const int later = static_cast<int>(TICK_RATE) / 5 / ticks;
        std::vector<float> owed;
        match.play(120 / ticks, [&](int frame) {
            if (frame == moved) match.server.scene().get<Transform>(match.walkers[0]).position.z += 1.0f;
            if (frame <= moved) return;
            const float drawn = positionOf(match.client.scene(), match.clientNet().localEntity()).z;
            owed.push_back(drawn - positionOf(match.server.scene(), match.walkers[0]).z);
        });
        const auto drawing = [](float z) { return std::fabs(z) > 0.5f; };
        const auto first = std::find_if(owed.begin(), owed.end(), drawing);
        REQUIRE(owed.end() - first > later);
        return *(first + later) / *first;
    };
    // The client's pose is within a position step of the server's.
    const float step       = 2.0f * Quantize::POSITION_STEP / 0.5f;
    const float everyFrame = owedLater(1);
    CHECK(everyFrame > 0.0f);
    CHECK(everyFrame < 1.0f);
    CHECK_NEAR(owedLater(4), everyFrame, 2.0f * step);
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

TEST("a replay of the tick ground rose under a sleeping body in wakes it again, though other ground rose since, and one the server moves is left to it") {
    Match match;
    const EntityId ground = layGround(match);

    const int late = 8;
    Relay relay(match.port, {}, 2 * late);  // Two turns a frame.
    bool woken = false, heard = false, remoteSlept = true, awake = true;
    int rise = 0;    // The frame the ground rose in.
    int told = 0;    // The first frame in which the client has the server's news of that tick.
    float before = 0.0f, lowest = 1.0f;
    float from   = 0.0f, to = 0.0f;
    match.play(240, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId own = sameSlot(client, match.crates[0]);
        const EntityId remote = sameSlot(client, match.crates[1]);
        const EntityId marker = sameSlot(client, match.crates[2]);  // On the floor and not on the ground, so only the server's news wakes it.
        const bool sleeps = bodyOf(client, own).sleeping;
        const bool allRest = sleeps && bodyOf(client, remote).sleeping && bodyOf(client, marker).sleeping && bodyOf(server, match.crates[0]).sleeping;

        // The server wakes this crate and it falls asleep again, so each replay starts from a snapshot that says it sleeps.
        if (!woken) {
            if (!allRest || !match.clientNet().localEntity()) return;
            woken = true;
            Rigidbody::wake(bodyOf(server, match.crates[0]));
        }
        match.clientNet().lease(client, {own});
        // Off the client's prediction, so that every snapshot is a correction.
        server.get<Transform>(match.walkers[0]).position.x += 0.01f;
        if (!heard) {
            heard = !sleeps;
            return;
        }
        const float walker = positionOf(client, match.clientNet().localEntity()).x;
        if (rise == 0) {
            if (!allRest) return;
            rise   = frame;
            before = positionOf(client, own).y;
            from   = walker;
            raiseGround(match.server, ground);
            raiseGround(match.client, ground);
            Rigidbody::wake(bodyOf(server, match.crates[2]));
            return;
        }
        // Until the server's news of the rise arrives, the replays leave the remote crate asleep.
        if (told == 0 && !bodyOf(client, marker).sleeping) told = frame;
        if (told == 0) remoteSlept = remoteSlept && bodyOf(client, remote).sleeping;
        if (frame == rise + 1) {
            // One corner, which is under neither crate.
            raiseGround(match.server, ground, 1);
            raiseGround(match.client, ground, 1);
        }
        if (frame == rise + 1 || frame > rise + late) return;
        to = walker;
        // Only the picture is eased back to the old place.
        awake  = awake && !sleeps;
        lowest = std::min(lowest, positionOf(client, own).y - before);
    }, &relay);

    REQUIRE(rise > 0);
    REQUIRE(to - from > 0.03f);
    // A replay of the rise can first show in frame rise + 2.
    REQUIRE(told > rise + 2);
    CHECK(lowest > 0.0f);
    CHECK(awake);
    CHECK(remoteSlept);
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

TEST("a command delivered twice presses once") {
    Match match;
    int jumps = 0;
    bool wasJumping = false;
    Relay relay(match.port);
    relay.duplicateUp(true);
    float serverWalked = 0.0f, clientWalked = 0.0f;
    match.play(220, [&](int frame) {
        if (frame == 40) match.hold(Key::D);
        if (frame == 60) match.hold(Key::D, false);
        if (frame == 79) {
            serverWalked = positionOf(match.server.scene(), match.walkers[0]).x + 2.0f;
            clientWalked = positionOf(match.client.scene(), match.clientNet().localEntity()).x + 2.0f;
        }
        if (frame == 80 || frame == 170) match.hold(Key::Space);
        if (frame == 81 || frame == 171) match.hold(Key::Space, false);
        const bool jumping = match.server.scene().get<CharacterController>(
            characterIn(match.server.scene())
        ).jumping;
        if (jumping && !wasJumping) ++jumps;
        wasJumping = jumping;
    }, &relay);

    CHECK(clientWalked > 1.0f);
    CHECK_NEAR(serverWalked, clientWalked, PREDICTED);
    CHECK(Walker::serverPresses == 2);
    CHECK(jumps == 2);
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

TEST("a client that predicted its character prone where the server's stands, at the same place, is stood up by a replay") {
    Match match;
    EntityId roof;
    int replayedBefore = 0;
    bool stood = false;
    match.play(150, [&](int frame) {
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        if (!mine) return;
        CharacterController& there = match.server.scene().get<CharacterController>(match.walkers[0]);
        CharacterController& here  = client.get<CharacterController>(mine);
        if (frame == 30) {
            for (CharacterController* walk : {&there, &here}) {
                walk->canGoProne   = true;
                walk->wantedStance = Stance::Prone;
            }
        }
        // At the client alone, a roof whose underside, at 0.8 m, leaves no room to crouch or stand.
        if (frame == 50) {
            const glm::vec3 at = positionOf(client, mine);
            roof = addBody(client, {at.x, 0.9f, at.z}, box({0.5f, 0.1f, 0.5f}), Physics::Motion::Static);
        }
        if (frame == 60) {
            there.wantedStance = Stance::Standing;
            here.wantedStance  = Stance::Standing;
            replayedBefore     = Walker::replayed;
        }
        if (frame > 60 && !stood && here.stance == Stance::Standing) {
            stood = true;
            client.destroyEntity(roof);
        }
    });
    CHECK(stood);
    CHECK(Walker::replayed > replayedBefore);
}

TEST("a replay starts from what the client's controller remembered at the tick it answers, so a character slowing down is not taken for shoved") {
    Match match;
    int  replayedBefore = 0;
    bool shovedHere     = false;
    bool shovedThere    = false;
    match.play(150, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        if (!mine) return;
        CharacterController& there = server.get<CharacterController>(match.walkers[0]);
        CharacterController& here  = client.get<CharacterController>(mine);
        if (frame == 30) {
            there.canBeShoved = true;
            here.canBeShoved  = true;
            match.hold(Key::D);
        }
        if (frame == 60) {
            match.hold(Key::D, false);
            replayedBefore = Walker::replayed;
        }
        // Small moves at the server alone, while it slows down, so that the client replays from several of those ticks.
        if (frame > 60 && frame <= 80) server.get<Transform>(match.walkers[0]).position.z += 0.01f;
        if (frame > 60) {
            shovedHere  = shovedHere || here.coasting();
            shovedThere = shovedThere || there.coasting();
        }
    });
    CHECK(Walker::replayed > replayedBefore);
    CHECK(!shovedThere);
    CHECK(!shovedHere);
}

TEST("a client's messages reach the server naming its entity, one over 255 bytes is refused, and a server sends none") {
    Match match;
    std::vector<uint8_t> heard;
    bool heardLongest = false;
    match.server.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent& said) {
        CHECK(said.entity == characterIn(match.server.scene()));
        if (said.bytes.size() == 2) heard.push_back(said.bytes[1]);
        else heardLongest = said.bytes.size() == MAX_MESSAGE_BYTES;
    });
    bool tooLong = true, none = true, longest = false, fromServer = true;
    uint8_t sent = 0;
    match.play(240, [&](int frame) {
        if (frame >= 60 && frame < 100) {
            const uint8_t message[] = {7, sent};
            if (match.clientNet().sendMessage(message, sizeof message)) ++sent;
        }
        if (frame == 100) {
            std::vector<uint8_t> big(MAX_MESSAGE_BYTES + 1, 1);
            tooLong    = match.clientNet().sendMessage(big.data(), big.size());
            none       = match.clientNet().sendMessage(big.data(), 0);
            longest    = match.clientNet().sendMessage(big.data(), MAX_MESSAGE_BYTES);
            fromServer = match.serverNet().sendMessage(big.data(), 1);
        }
    });

    CHECK(!tooLong);
    CHECK(!none);
    CHECK(longest);
    CHECK(heardLongest);
    CHECK(!fromServer);
    // One a frame, under the most that may wait for an answer.
    CHECK(sent == 40);
    CHECK(heard.size() == sent);
}

TEST("a message said offline comes back to this end at its next flush, as a server hears one") {
    Game game;
    std::vector<PlayerMessageEvent> heard;
    game.events().subscribe<PlayerMessageEvent>([&](const PlayerMessageEvent& said) {
        heard.push_back(said);
    });
    const std::vector<uint8_t> move = {7, 1, 2};
    const std::vector<uint8_t> big(MAX_MESSAGE_BYTES + 1, 1);
    bool taken = false, tooLong = true, none = true;
    size_t heardThen = 0;
    game.run(2, [&](int frame) {
        if (frame != 1) return;
        NetSession& net = game.engine().net();
        taken     = net.sendMessage(move.data(), move.size());
        tooLong   = net.sendMessage(big.data(), big.size());
        none      = net.sendMessage(big.data(), 0);
        REQUIRE(net.sendMessage(big.data(), MAX_MESSAGE_BYTES));
        heardThen = heard.size();
    });

    CHECK(taken);
    CHECK(!tooLong);
    CHECK(!none);
    CHECK(heardThen == 0);
    REQUIRE(heard.size() == 2);
    CHECK(heard[1].bytes.size() == MAX_MESSAGE_BYTES);
    CHECK(heard[0].player == NO_PLAYER);
    CHECK(!heard[0].entity);
    CHECK(heard[0].bytes == move);
}

TEST("worldTime reads alike on the server and its client, however long each has run") {
    Match match;
    // The client's own clock is half a second ahead.
    match.client.clock().requestStep(30);
    double serverTime = 0.0, clientTime = 0.0;
    match.play(120, [&](int frame) {
        if (frame != 120) return;
        serverTime = worldTime(match.serverNet(), match.server.clock());
        clientTime = worldTime(match.clientNet(), match.client.clock());
    });

    CHECK(serverTime > 1.5);
    CHECK(clientTime < serverTime);
    CHECK(serverTime - clientTime <= NET_SNAPSHOTS_BEHIND / TICK_RATE);
}

TEST("a client that opens its world and joins in one breath, as the runtime does behind its cover, plays the server's") {
    Match match;
    match.play(80, [&](int frame) {
        if (frame == 5) {
            match.client.scene().clear();
            match.lay(match.client, 1);
            REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        }
        if (frame < 80) return;
        CHECK(match.clientNet().isPlaying());
        CHECK(match.serverNet().playerCount() == 1);
    }, nullptr, false);
    CHECK(countInLog("left the game") == 0);
}

TEST("a playing client that loads a world of its own leaves the game and plays that world") {
    Match match;
    EntityId mine;
    float dropped = 0.0f, landed = 0.0f;
    match.play(120, [&](int frame) {
        Scene& client = match.client.scene();
        // As when a menu's Quit loads the menu.
        if (frame == 60) {
            REQUIRE(match.clientNet().isPlaying());
            client.clear();
            addFloor(client);
            mine    = addCrate(client, {0.0f, 5.0f, 0.0f});
            dropped = positionOf(client, mine).y;
        }
        if (frame < 120) return;
        landed = positionOf(client, mine).y;
        CHECK(match.clientNet().isOffline());
        CHECK(match.clientNet().ending() == NetEnd::LeftForOwnWorld);
        CHECK(match.serverNet().playerCount() == 0);
    });
    CHECK(landed < dropped - 1.0f);
    CHECK(countInLog("not by the server") == 0);
}

TEST("a client that lost its server and loads a world of its own plays it offline") {
    Match match;
    Relay relay(match.port);
    EntityId mine;
    float dropped = 0.0f, landed = 0.0f;
    NetEnd why    = NetEnd::None;
    match.play(460, [&](int frame) {
        Scene& client = match.client.scene();
        if (frame == 30) relay.cut();
        if (frame == 400) {
            REQUIRE(match.clientNet().isDisconnected());
            why = match.clientNet().ending();
            client.clear();
            addFloor(client);
            mine    = addCrate(client, {0.0f, 5.0f, 0.0f});
            dropped = positionOf(client, mine).y;
        }
        if (frame < 460) return;
        landed = positionOf(client, mine).y;
        CHECK(match.clientNet().isOffline());
        CHECK(why == NetEnd::ServerSilent);
        CHECK(match.clientNet().ending() == why);
    }, &relay);
    CHECK(landed < dropped - 1.0f);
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

template <typename Head>
size_t bytesOf() {
    std::vector<uint8_t> bytes;
    BitWriter out(bytes, MAX_PAYLOAD);
    Head{}.write(out);
    return bytes.size();
}

} // namespace

TEST("a peer that keeps sending what does not decode is said once, at either end") {
    Match match;
    // Once both play, cuts every command packet past its preamble and every snapshot past its header.
    Relay relay(match.port, [&](size_t index, bool up, std::vector<uint8_t>& bytes) {
        const NetMessage kind = up ? NetMessage::Command : NetMessage::Snapshot;
        const size_t cut = KIND + 1 + (up ? bytesOf<CommandPreamble>() : bytesOf<SnapshotHeader>());
        if (index > 60 && bytes.size() > cut && bytes[KIND] == static_cast<uint8_t>(kind)) bytes.resize(cut);
        return true;
    });
    match.play(180, {}, &relay);
    CHECK(countInLog("sent a command packet that did not decode") == 1);
    CHECK(countInLog("A snapshot did not decode") == 1);
}

TEST("a client logs each kind of payload that does not decode once, a snapshot, a world and one it does not know, and plays on") {
    Match match;
    // Once it plays, three snapshots in eight come as a kind alone: their own, a world's and one that no build knows.
    Relay relay(match.port, [&](size_t index, bool up, std::vector<uint8_t>& bytes) {
        constexpr NetMessage CLAIMED[] = {NetMessage::Snapshot, NetMessage::World, NetMessage::Count};
        if (up || index <= 60 || index % 8 >= std::size(CLAIMED) || bytes.size() <= KIND) return true;
        bytes.resize(KIND + 1);
        bytes[KIND] = static_cast<uint8_t>(CLAIMED[index % 8]);
        return true;
    });
    match.play(180, [&](int frame) {
        if (frame == 180) CHECK(match.clientNet().isPlaying());
    }, &relay);
    CHECK(countInLog("A snapshot did not decode") == 1);
    CHECK(countInLog("The name of the server's scene did not decode") == 1);
    CHECK(countInLog("A payload of the server's did not decode") == 1);
}

TEST("a join to a server of another protocol is refused, and the client says it is another build") {
    Host other;
    REQUIRE(other.open(0, NET_PROTOCOL + 1));
    Host::Event event;
    Game client;
    REQUIRE(client.join(loopback(other.localPort()), TICK_RATE));
    NetSession& net = client.engine().net();
    client.run(30, [&](int frame) {
        other.update(1.0f / static_cast<float>(TICK_RATE));
        while (other.poll(event)) {}
        if (frame < 30) return;
        CHECK(net.isDisconnected());
        CHECK(net.ending() == NetEnd::OtherBuild);
    });
    CHECK(countInLog("another protocol") == 1);
}

TEST("a join at another tick rate is refused, saying why") {
    Match match(1, 30);
    match.play(60, [&](int frame) {
        if (frame < 60) return;
        CHECK(match.clientNet().isDisconnected());
        CHECK(match.clientNet().ending() == NetEnd::OtherBuild);
        CHECK(match.serverNet().playerCount() == 0);
    });
    CHECK(countInLog("This end ticks at 30 a second") == 1);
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

TEST("a join to no address is refused at once, saying so") {
    Game game;
    NetSession& net = game.engine().net();
    CHECK(!net.connect(Address{}));
    CHECK(net.isOffline());
    CHECK(net.ending() == NetEnd::NoAddress);
    CHECK(countInLog("Cannot join") == 1);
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

TEST("a join by a name that no lookup finds is refused, saying so") {
    Game game;
    NetSession& net = game.engine().net();
    game.giveGame(playedProject());

    REQUIRE(net.connect(NOWHERE));
    CHECK(net.role() == NetRole::Client);
    REQUIRE(game.runUntil(LOOKUP_FRAMES, [&](int) { giveWay(); return net.isDisconnected(); }) >= 0);
    CHECK(net.ending() == NetEnd::NoAddress);
    CHECK(countInLog("Cannot join " + NOWHERE) == 1);
}

TEST("a join by an address in words that names no port plays at the project's once the server is found") {
    Match match;
    NetSession& net = match.clientNet();
    Project served  = playedProject();
    served.netPort = match.port;
    match.client.giveGame(served);
    REQUIRE(net.connect("127.0.0.1"));
    CHECK(match.playUntil(LOOKUP_FRAMES, [&](int) { giveWay(); return net.isPlaying(); }, nullptr, false) >= 0);
}

TEST("a join from another world than the server's is refused where no scene file names that one, saying so") {
    Match match(2);
    match.play(60, [&](int frame) {
        if (frame < 60) return;
        CHECK(match.clientNet().isDisconnected());
        CHECK(match.clientNet().ending() == NetEnd::OtherBuild);
        CHECK(match.serverNet().playerCount() == 0);
    });
    CHECK(countInLog("no scene file") == 1);
}

TEST("a join with another version of the game is refused, and each end logs the version it has") {
    Match match;
    Project newer = playedProject();
    newer.version = "1.1.0";
    match.client.giveGame(newer);
    REQUIRE(match.clientNet().connect(loopback(match.port)));
    match.play(60, [&](int frame) {
        if (frame < 60) return;
        CHECK(match.clientNet().isDisconnected());
        CHECK(match.clientNet().ending() == NetEnd::OtherBuild);
        CHECK(match.serverNet().playerCount() == 0);
    }, nullptr, false);
    CHECK(countInLog("it is not version ''") == 1);
    CHECK(countInLog("This end plays version '1.1.0'") == 1);
}

TEST("a join with another set of actions is refused, and the server logs the first refusal once") {
    Match match;
    match.client.engine().input().setActions({{"Fire", {InputBinding::key(Key::F)}}});
    Relay relay(match.port);
    relay.duplicateUp(true);
    match.play(120, [&](int frame) {
        if (frame < 120) return;
        CHECK(match.clientNet().isDisconnected());
        CHECK(match.serverNet().playerCount() == 0);
        const std::string said = match.serverNet().describe();
        const size_t refused   = said.find("refused ");
        REQUIRE(refused != std::string::npos);
        CHECK(std::atoi(said.c_str() + refused + 8) >= 2);
    }, &relay);
    CHECK(countInLog("Refusing") == 1);
}

TEST_WITH_INFO_LOG("a join that the game declines is counted each time it comes, and the server logs the first alone") {
    Match match;
    match.serverNet().onSpawn([](Scene&, ResourceManager&, PlayerId) { return EntityId{}; }, {});
    Relay relay(match.port);
    relay.duplicateUp(true);
    match.play(120, [&](int frame) {
        if (frame < 120) return;
        CHECK(match.clientNet().ending() == NetEnd::Declined);
        const std::string before = " full and ";
        const std::string said   = match.serverNet().describe();
        const size_t declined    = said.find(before);
        REQUIRE(declined != std::string::npos);
        CHECK(std::atoi(said.c_str() + declined + before.size()) >= 2);
    }, &relay);
    CHECK(countInLog("Refusing") == 1);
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

TEST("a server reads no more datagrams in a frame than its seats send in the longest one, so a join behind as many waits a frame") {
    constexpr uint32_t SEATS = 1;
    const auto most = static_cast<size_t>(std::ceil(SEATS * NET_COMMAND_RATE * Config::MAX_FRAME_ACCUMULATOR));
    // The frame the client is seated in, with @p junk datagrams ahead of its join.
    const auto seatedBehind = [&](size_t junk) {
        Match match;
        REQUIRE(match.server.serve(match.port, SEATS, TICK_RATE));
        UdpSocket flood;
        REQUIRE(flood.open(0));
        const uint8_t byte = 0;
        for (size_t i = 0; i < junk; ++i) REQUIRE(flood.send(loopback(match.port), &byte, 1));
        return match.playUntil(60, [&](int) { return match.serverNet().playerCount() == 1; });
    };
    const int alone = seatedBehind(0);
    REQUIRE(alone > 0);
    CHECK(seatedBehind(most - 1) == alone);
    CHECK(seatedBehind(most) == alone + 1);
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

TEST("a server that serves again says its first refusal of a mismatched join again") {
    Match match;
    match.client.engine().input().setActions({{"Fire", {InputBinding::key(Key::F)}}});
    match.play(120, [&](int frame) {
        if (frame == 50) REQUIRE(match.server.serve(match.port, 4, TICK_RATE));
        if (frame == 60) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
    });
    CHECK(countInLog("Refusing") == 2);
}

TEST("a client that leaves and joins again is seated afresh") {
    Match match;
    match.play(200, [&](int frame) {
        if (frame == 60) match.clientNet().close();
        if (frame == 100) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame < 200) return;
        CHECK(match.serverNet().playerCount() == 1);
        CHECK(match.clientNet().isPlaying());
        CHECK(match.clientNet().localEntity());
    });
}

TEST("every reason an entity stays off the wire has words, and being on it has none") {
    const NetSilence reasons[] = {
        NetSilence::None,
        NetSilence::InsidePrefabInstance,
        NetSilence::PosedByAnimation,
        NetSilence::StaticBody,
        NetSilence::FixedMesh,
        NetSilence::Local,
    };
    for (const NetSilence reason : reasons) {
        const NetSilenceText text = explain(reason);
        if (reason == NetSilence::None) {
            CHECK(text.label == nullptr);
            CHECK(text.explanation == nullptr);
            continue;
        }
        REQUIRE(text.label);
        REQUIRE(text.explanation);
        CHECK(std::strlen(text.label) > 0);
        CHECK(std::strlen(text.explanation) > 0);
    }
}

TEST("Rewind puts the other players back where the shooter saw them, for one query") {
    Match match;
    float present = 0.0f, rewound = 0.0f, after = 0.0f, onClient = 0.0f, onClientRewound = 0.0f;
    match.playTwo(150, [&](int frame) {
        if (frame == 30) match.hold(Key::W, true, &match.second);
        if (frame != 120) return;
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
    }
    Match match;
    std::vector<EntityId> spawned;
    match.playTwo(160, [&](int frame) {
        Scene& server = match.server.scene();
        const auto spawn = [&](const char* prefab, float x) {
            Transform at;
            at.position = {x, 0.5f, 10.0f};
            spawned.push_back(match.serverNet().instantiateShared(server, match.server.resources(), prefab, at));
            REQUIRE(spawned.back());
        };
        if (frame == 40) {
            for (int i = 0; i < 20; ++i) {
                spawn("prefabs/crate.json", 1.5f * static_cast<float>(i));
                if (i % 2 == 0) server.remove<CharacterController>(spawned.back());
            }
            spawn("prefabs/post.json", -4.0f);
            spawn("prefabs/post.json", -6.0f);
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
        if (frame < 160) return;
        for (Game* end : {&match.client, &match.second}) {
            Scene& scene = end->scene();
            for (const EntityId one : spawned) {
                const EntityId copy = sameSlot(scene, one);
                REQUIRE(scene.isAlive(copy));
                CHECK(scene.has<Collider>(copy));
                CHECK(scene.has<CharacterController>(copy) == server.has<CharacterController>(one));
            }
        }
    }, 100);
}

TEST("a client whose character the server spawns from a prefab drives it whole from its first tick, and joining logs nothing") {
    openProject();
    {
        World author;
        const EntityId walker = addWalker(author.scene, glm::vec3(0.0f));
        REQUIRE(Prefab::save(author.scene, walker, "prefabs/player.json", author.resources));
    }
    Match match;
    // Or the client would say that it has none.
    addEye(match.server);
    addEye(match.client);
    NetSession& net = match.serverNet();
    net.onSpawn(
        [&net](Scene& scene, ResourceManager& resources, PlayerId) {
            Transform at;
            at.position = {0.0f, 0.9f, 4.0f};
            return net.instantiateShared(scene, resources, "prefabs/player.json", at);
        },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    float movedBeforeAnswer = 0.0f;
    match.play(60, [&](int frame) {
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        if (frame == 40) match.hold(Key::D);
        if (frame == 42) {
            REQUIRE(client.has<PrefabInstance>(mine));
            const EntityId theirs = sameSlot(match.server.scene(), mine);
            movedBeforeAnswer = positionOf(client, mine).x - positionOf(match.server.scene(), theirs).x;
        }
    });

    CHECK(movedBeforeAnswer > 0.005f);
    CHECK(logText().empty());
}

TEST("a client that made entities of its own before it joined, as a HUD, drives the character the server spawns from a prefab, and joining logs no warning") {
    openProject();
    {
        World author;
        const EntityId walker = addWalker(author.scene, glm::vec3(0.0f));
        const EntityId hat    = author.scene.createEntity();
        author.scene.add(hat, Transform{});
        HierarchyOperations::setParent(author.scene, hat, walker);
        REQUIRE(Prefab::save(author.scene, walker, "prefabs/player.json", author.resources));
    }
    Match match;
    addEye(match.server);
    addEye(match.client);
    for (int i = 0; i < 4; ++i) match.client.scene().createEntity();
    NetSession& net = match.serverNet();
    EntityId theirs;
    net.onSpawn(
        [&](Scene& scene, ResourceManager& resources, PlayerId) {
            Transform at;
            at.position = {0.0f, 0.9f, 4.0f};
            theirs      = net.instantiateShared(scene, resources, "prefabs/player.json", at);
            return theirs;
        },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    match.play(90, [&](int frame) {
        if (frame == 30) match.hold(Key::D);
        if (frame == 45) match.hold(Key::D, false);
        if (frame < 90) return;
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        REQUIRE(mine);
        CHECK(childrenOf(client, mine) == 1);
        // The client's own stand in the slots of both.
        CHECK(mine.slot() != theirs.slot());
        CHECK(Prefab::builtSlotsOf(client, mine) != Prefab::builtSlotsOf(server, theirs));
        CHECK(positionOf(client, mine).x > 0.1f);
        CHECK_NEAR(positionOf(client, mine), positionOf(server, theirs), PREDICTED);
    });
    CHECK(logText().empty());
}

TEST("a client's own entity made before it joined is not written over by the server's in its slot") {
    Match match;
    EntityId mineAlone, serversNew;
    match.play(120, [&](int frame) {
        // Created offline in the next free slot, which the server later fills with an entity of its own.
        if (frame == 5) mineAlone = addCrate(match.client.scene(), {0.0f, 6.0f, 9.0f});
        if (frame == 10) REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
        if (frame == 50) serversNew = addCrate(match.server.scene(), {4.0f, 6.0f, 9.0f});
        if (frame == 120) CHECK(match.clientNet().simulates(match.client.scene(), mineAlone));
    }, nullptr, false);

    Scene& client = match.client.scene();
    REQUIRE(client.isAlive(mineAlone));
    // Where it fell. The server's crate is 4 m away.
    CHECK_NEAR(positionOf(client, mineAlone).x, 0.0f, 0.05f);
    // The server's new crate, in whatever slot was free on the client.
    int at4 = 0;
    client.forEach<Rigidbody>(
        [&](EntityId id, Rigidbody&) { at4 += std::fabs(positionOf(client, id).x - 4.0f) < 0.01f; }
    );
    CHECK(at4 == 1);
    CHECK(serversNew.slot() == mineAlone.slot());
}

TEST_WITH_INFO_LOG("a client's own entities made while it plays leave the server's slots free, so a spawn lands in them") {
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
    EntityId spawned;
    match.play(120, [&](int frame) {
        if (frame == 30) {
            for (int i = 0; i < 4; ++i) match.client.scene().createEntity();
        }
        if (frame == 40) {
            Game& server = match.server;
            Transform at;
            at.position = {6.0f, 2.0f, 6.0f};

            spawned = match.serverNet().instantiateShared(server.scene(), server.resources(), "prefabs/chest.json", at);
        }
    });
    REQUIRE(spawned);
    const Scene& client = match.client.scene();
    const EntityId copy = sameSlot(match.client.scene(), spawned);
    REQUIRE(client.isAlive(copy));
    CHECK(client.has<PrefabInstance>(copy));
    CHECK(Prefab::builtSlotsOf(client, copy) == Prefab::builtSlotsOf(match.server.scene(), spawned));
    CHECK(countInLog("was not built into every slot") == 0);
}

TEST("once its session ends, a client's own entities take any free slot again") {
    Match match;
    uint32_t keptBelow = 0;
    match.play(60, [&](int frame) {
        if (frame == 30) keptBelow = match.client.scene().slotFloor();
        if (frame == 40) match.clientNet().close();
    });

    Scene& client = match.client.scene();
    const uint32_t freed = match.crates[0].slot();
    REQUIRE(freed < keptBelow);
    client.destroyEntity(client.liveAt(freed));
    CHECK(client.createEntity().slot() == freed);
}
