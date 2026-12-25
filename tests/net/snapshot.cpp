// What a server's snapshot says of a world, and what the client makes of it.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/slot_allocator.h"
#include "base/math/random.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "net/replication/names.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/wire/codecs.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"
#include "resource/resource_manager.h"
#include "system/physics/authoring/ragdoll_build.h"
#include "vkm_network/bit_stream.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/match.h"
#include "harness/rig.h"
#include "harness/scratch.h"

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace SnapshotLoad {

// Each takes on the wire what its texts do.
struct Cargo {
    std::string label;
    std::string list;
};

struct Freight {
    std::string label;
    std::string list;
};

struct Aim {
    Vkm::Engine::EntityId at;
};

} // namespace SnapshotLoad

VKM_REFLECT_BEGIN(::SnapshotLoad::Cargo)
    VKM_F(label)
    VKM_F(list)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::SnapshotLoad::Freight)
    VKM_F(label)
    VKM_F(list)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::SnapshotLoad::Aim)
    VKM_F(at)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace SnapshotLoad;

namespace {

// A server's world, told to one client by hand.
struct Telling {
    Game             server;
    Scene&           world    = server.scene();
    NetBaseline      told{64};
    NetBudget        budget;        // Of each snapshot.
    uint32_t         tick     = 0;  // Of the newest one, which is its packet's sequence too until the time stands.
    uint16_t         sequence = 0;
    NetSnapshotStats last;          // What the newest holds.

    std::vector<uint8_t> say(bool stands = false) {
        if (!stands) ++tick;
        ++sequence;
        NetSilenceMap silence;
        silence.build(world);
        std::vector<uint8_t> bytes;
        Vkm::Network::BitWriter out(bytes, budget.bytes);
        last = writeSnapshot(world, silence, tick, sequence, budget, told, out);
        return bytes;
    }

    // One that is confirmed at once.
    std::vector<uint8_t> tell() {
        std::vector<uint8_t> bytes = say();
        told.confirm(sequence);
        return bytes;
    }
};

// A client that shows what it takes at once.
struct Listener {
    Scene                 scene;
    NetNames              names;
    uint32_t              heard = 0;
    std::vector<EntityId> had;    // By slot: what the server and
    std::vector<EntityId> shown;  // this end had in it after the last snapshot taken.

    void take(const std::vector<uint8_t>& bytes, uint32_t tick) {
        NetSnapshotOutline said;
        Vkm::Network::BitReader whole(bytes.data(), bytes.size());
        REQUIRE(outlineSnapshot(whole, heard, said));
        heard = tick;
        for (const uint32_t slot : said.lost) names.forget(scene, slot);
        for (const NetSnapshotOutline::Described& entity : said.described) names.claim(scene, entity.slot);
        auto bySlot = [&](uint32_t slot) { return names.find(scene, slot); };
        for (const NetSnapshotOutline::Described& entity : said.described) {
            readDescribed(scene, names.find(scene, entity.slot), UINT32_MAX, bytes, entity, bySlot);
        }
    }

    // How many slots hold something else than the server's do: an entity or none, the same one still or another by now, its place and what it has.
    int apart(const Scene& world) {
        const uint32_t slots = std::max(world.slotExtent(), static_cast<uint32_t>(had.size()));
        had.resize(slots);
        shown.resize(slots);
        int count = 0;
        for (uint32_t slot = 1; slot < slots; ++slot) {
            const EntityId theirs = world.liveAt(slot);
            const EntityId ours   = names.find(scene, slot);
            const bool same = (theirs == had[slot]) == (ours == shown[slot]);
            const auto  where = [](const Scene& in, EntityId id) { return id ? in.get<Transform>(id).position : glm::vec3(0.0f); };
            const auto  hasBody = [](const Scene& in, EntityId id) { return in.has<Rigidbody>(id); };
            const bool near = glm::distance(where(world, theirs), where(scene, ours)) < 2.0f * Quantize::POSITION_STEP;
            count += !same || !theirs != !ours || !near || hasBody(world, theirs) != hasBody(scene, ours);
            had[slot]   = theirs;
            shown[slot] = ours;
        }
        return count;
    }

    // How many entities name another here than the server's do, or none.
    int astray(const Scene& world) const {
        int count = 0;
        world.forEach<Aim>([&](EntityId entity, const Aim& aim) {
            const Aim* ours = scene.tryGet<Aim>(names.find(scene, entity.slot()));
            count += !ours || !ours->at || ours->at != names.find(scene, aim.at.slot());
        });
        return count;
    }
};

// In a slot of the test's choice, with a label of that many letters.
EntityId addCargo(Scene& world, uint32_t slot, size_t letters) {
    const EntityId made = world.createEntityAt(slot);
    world.add(made, Cargo{std::string(letters, 'x'), {}});
    return made;
}

EntityId addAt(Scene& world, float height) {
    const EntityId body = world.createEntity();
    Transform at;
    at.position.y = height;
    world.add(body, at);
    return body;
}

} // namespace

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
        writeSnapshot(scene, silence, 1, 1, budget, told, out);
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
    NetSnapshotOutline said;
    EntityId made;
    const auto send = [&](uint16_t sequence) {
        NetSilenceMap silence;
        silence.build(world);
        std::vector<uint8_t> bytes;
        const NetBudget budget;
        Vkm::Network::BitWriter out(bytes, budget.bytes);
        writeSnapshot(world, silence, sequence, sequence, budget, told, out);
        told.confirm(sequence);
        Vkm::Network::BitReader whole(bytes.data(), bytes.size());
        REQUIRE(outlineSnapshot(whole, 0, said));
        if (!made) made = client.scene().createEntityAt(SlotAllocator::MAX_CLAIMED_INDEX);
        auto bySlot = [&](uint32_t slot) { return client.scene().liveAt(slot); };
        for (const NetSnapshotOutline::Described& entity : said.described) {
            readDescribed(client.scene(), bySlot(entity.slot), UINT32_MAX, bytes, entity, bySlot);
        }
    };

    send(1);
    REQUIRE(said.described.size() == 1);
    CHECK(said.described.front().slot == SlotAllocator::MAX_CLAIMED_INDEX);
    CHECK_NEAR(client.scene().get<Transform>(made).position, at.position, Quantize::POSITION_STEP);

    world.destroyEntity(highest);
    send(2);
    CHECK(said.lost == std::vector<uint32_t>{SlotAllocator::MAX_CLAIMED_INDEX});
    CHECK(said.described.empty());
}

TEST("a snapshot with any one bit wrong names no slot that an entity cannot have") {
    registerEngineNetTypes();
    Telling telling;
    const EntityId body = addAt(telling.world, 1.0f);
    REQUIRE(body.slot() == 1);
    const std::vector<uint8_t> bytes = telling.say();
    int read = 0;
    for (size_t bit = 0; bit < 8 * bytes.size(); ++bit) {
        std::vector<uint8_t> wrong = bytes;
        wrong[bit / 8] ^= static_cast<uint8_t>(1u << (bit % 8));
        Vkm::Network::BitReader in(wrong.data(), wrong.size());
        NetSnapshotOutline said;
        if (!outlineSnapshot(in, 0, said)) continue;
        ++read;
        for (const NetSnapshotOutline::Described& entity : said.described) {
            CHECK(entity.slot > 0);
            CHECK(entity.slot <= SlotAllocator::MAX_CLAIMED_INDEX);
        }
    }
    CHECK(read > 0);
}

TEST("a snapshot is waited for until as many newer ones have gone as the session reaches back, and then what it said is said again") {
    registerEngineNetTypes();
    Game server;
    Scene& world = server.scene();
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
            return writeSnapshot(world, silence, sequence, sequence, budget, told, out).entitiesWritten;
        };
        REQUIRE(send(1) > 0);
        // None of the newer ones is acknowledged, so each says the body again.
        for (uint32_t i = 1; i <= newer; ++i) CHECK(send(static_cast<uint16_t>(1 + i)) == 1);
        told.confirm(1);
        CHECK((send(static_cast<uint16_t>(2 + newer)) == 0) == (newer < REACH));
        world.destroyEntity(body);
    }
}

TEST("an end that is said again ends nothing at a client that heard it beside the entity in the slot now, and does at one that did not") {
    registerEngineNetTypes();
    Game server;
    Scene& world = server.scene();
    const auto add = [&] {
        const EntityId body = world.createEntity();
        world.add(body, Transform{});
        return body;
    };
    NetBaseline told(8);
    // The ends in the snapshot of @p tick, for a client whose newest before it was that of @p heard.
    const auto endsIn = [&](uint32_t tick, uint32_t heard) {
        NetSilenceMap silence;
        silence.build(world);
        std::vector<uint8_t> bytes;
        const NetBudget budget;
        Vkm::Network::BitWriter out(bytes, budget.bytes);
        writeSnapshot(world, silence, tick, static_cast<uint16_t>(tick), budget, told, out);
        Vkm::Network::BitReader in(bytes.data(), bytes.size());
        NetSnapshotOutline said;
        REQUIRE(outlineSnapshot(in, heard, said));
        return said.lost.size();
    };

    EntityId body = add();
    CHECK(endsIn(1, 0) == 0);
    told.confirm(1);
    world.destroyEntity(body);
    // The slot is empty: the end is of whatever a client has there.
    CHECK(endsIn(2, 1) == 1);
    CHECK(endsIn(3, 2) == 1);
    for (const uint32_t tick : {4u, 7u}) {
        body = add();
        CHECK(endsIn(tick, tick - 1) == 1);
        CHECK(endsIn(tick + 1, tick - 1) == 1);
        CHECK(endsIn(tick + 2, tick) == 0);
        world.destroyEntity(body);
    }
    // The client confirms the entity of tick 4, which is gone by now too, as is the one that took its place.
    body = add();
    CHECK(endsIn(10, 9) == 1);
    told.confirm(4);
    CHECK(endsIn(11, 10) == 0);
    CHECK(endsIn(12, 9) == 1);
    told.confirm(12);
    CHECK(endsIn(13, 12) == 0);

    // While the server's time stands, one heard at this tick may have come before the end.
    world.destroyEntity(body);
    body = add();
    for (int i = 0; i < 3; ++i) CHECK(endsIn(13, 13) == 1);
    // It moves on by a tick, and stands again.
    CHECK(endsIn(14, 13) == 1);
    CHECK(endsIn(14, 14) == 0);
    CHECK(endsIn(15, 14) == 0);
}

TEST("a value that goes back, a component taken off and a slot given to another entity reach a client whichever packets or acknowledgements are lost") {
    registerEngineNetTypes();
    enum Fate { TAKEN, UNCONFIRMED, LOST, FATES };
    constexpr int STEPS = 4;
    int fates = 1;
    for (int i = 0; i < STEPS; ++i) fates *= FATES;

    for (int link = 0; link < fates; ++link) {
        Telling telling;
        Listener client;
        Scene& world = telling.world;
        const EntityId body = addAt(world, 0.0f);
        EntityId guest = addAt(world, 1.0f);
        client.take(telling.say(), telling.tick);
        CHECK(client.apart(world) == 0);
        telling.told.confirm(1);

        int fate = link;
        // After the steps, two that arrive and are confirmed: then it is quiet.
        for (int step = 0; step < STEPS + 2; ++step, fate /= FATES) {
            const bool back = step % 2 == 1;
            world.get<Transform>(body).position.y = back ? 0.0f : 1.0f;
            if (step < STEPS) {
                world.destroyEntity(guest);
                guest = addAt(world, 2.0f + static_cast<float>(step));
                if (back) world.remove<Rigidbody>(body);
                else      world.add(body, Rigidbody{});
            }
            const std::vector<uint8_t> bytes = telling.say();
            CHECK(telling.last.entitiesDeferred == 0);
            const int now = step < STEPS ? fate % FATES : TAKEN;
            if (now == LOST) continue;
            client.take(bytes, telling.tick);
            CHECK(client.apart(world) == 0);
            if (now == TAKEN) telling.told.confirm(static_cast<uint16_t>(telling.tick));
        }
    }
}

TEST("an end that gives way to as many others as one snapshot says is heard later by a client that missed it before") {
    registerEngineNetTypes();
    constexpr uint32_t MOST = 64;
    Telling telling;
    Listener client;
    Scene& world = telling.world;
    std::vector<EntityId> others;
    for (uint32_t i = 0; i < MOST; ++i) others.push_back(addAt(world, 0.0f));
    const EntityId body = addAt(world, 1.0f);
    client.take(telling.say(), telling.tick);
    REQUIRE(client.apart(world) == 0);
    telling.told.confirm(static_cast<uint16_t>(telling.tick));

    // Its end is said beside the next one in its slot, and lost on the way.
    world.destroyEntity(body);
    REQUIRE(addAt(world, 2.0f).slot() == body.slot());
    telling.say();
    CHECK(telling.last.entitiesLost == 1);

    for (const EntityId other : others) world.destroyEntity(other);
    client.take(telling.say(), telling.tick);
    REQUIRE(telling.last.entitiesLost == MOST);
    REQUIRE(telling.last.entitiesDeferred == 1);
    telling.told.confirm(static_cast<uint16_t>(telling.tick));
    client.take(telling.say(), telling.tick);
    CHECK(client.apart(world) == 0);
}

TEST("each snapshot that a client takes leaves it with the server's world of that tick, through short lives, lost packets and late or lost acknowledgements") {
    registerEngineNetTypes();
    Telling telling;
    Listener client;
    Scene& world = telling.world;
    Vkm::Engine::Math::Rng random(12);

    // The world both load, of which the server's has changed before the client joins.
    std::vector<EntityId> bodies;
    for (int i = 0; i < 4; ++i) {
        for (Scene* scene : {&world, &client.scene}) scene->add(addAt(*scene, 0.0f), Rigidbody{});
        bodies.push_back(world.liveAt(static_cast<uint32_t>(world.slotExtent() - 1)));
        telling.told.seed(bodies.back());
    }
    client.names.adoptWorld(client.scene);
    client.apart(world);
    world.remove<Rigidbody>(bodies[0]);
    world.destroyEntity(bodies[1]);
    bodies.erase(bodies.begin() + 1);

    struct Answer {
        uint16_t sequence = 0;
        uint32_t due      = 0;
    };
    std::vector<Answer> answers;
    int taken = 0;
    for (int round = 0; round < 4000; ++round) {
        const int  picked = bodies.empty() ? 0 : random.nextInt(0, static_cast<int>(bodies.size()) - 1);
        const auto body   = bodies.begin() + picked;
        const int  what   = random.nextInt(0, 5);
        if (what == 0 && bodies.size() < 6) {
            bodies.push_back(addAt(world, 0.0f));
        } else if (what == 1 && !bodies.empty()) {
            world.destroyEntity(*body);
            bodies.erase(body);
        } else if (what == 2 && !bodies.empty()) {
            if (world.has<Rigidbody>(*body)) world.remove<Rigidbody>(*body);
            else                             world.add(*body, Rigidbody{});
        } else if (what == 3 && !bodies.empty()) {
            float& height = world.get<Transform>(*body).position.y;
            height = 1.0f - height;
        }

        const std::vector<uint8_t> bytes = telling.say();
        CHECK(telling.last.entitiesDeferred == 0);
        // An acknowledgement comes after some others, later than one after it, or never.
        for (size_t i = answers.size(); i-- > 0;) {
            if (answers[i].due > telling.tick) continue;
            telling.told.confirm(answers[i].sequence);
            answers.erase(answers.begin() + static_cast<std::ptrdiff_t>(i));
        }
        if (random.nextInt(0, 9) < 3) continue;
        client.take(bytes, telling.tick);
        ++taken;
        CHECK(client.apart(world) == 0);
        if (random.nextInt(0, 9) < 2) continue;
        answers.push_back({static_cast<uint16_t>(telling.tick), telling.tick + static_cast<uint32_t>(random.nextInt(1, 12))});
    }
    CHECK(taken > 2000);

    // Quiet: once all is confirmed, a snapshot says nothing.
    for (int i = 0; i < 2; ++i) {
        client.take(telling.say(), telling.tick);
        telling.told.confirm(static_cast<uint16_t>(telling.tick));
    }
    CHECK(client.apart(world) == 0);
    CHECK(telling.say().size() <= 2);
}

TEST("an entity that fits no snapshot beside the client's own is said to be too large, and one that is sent never is, however far apart their slots are") {
    registerEngineNetTypes();
    NetSchema::replicate<Cargo>();
    constexpr size_t ROOM = 100;  // More letters than fit beside the client's own.
    // The slots of the client's own entity, zero for none, and of the other.
    for (const auto& [mine, theirs] : std::vector<std::pair<uint32_t, uint32_t>>{{0, 5}, {5, 6}, {6, 5}, {5, 300}, {130, 10}, {300, 310}}) {
        size_t fullest = 0;
        for (size_t letters = 0; letters < ROOM; ++letters) {
            Telling telling;
            telling.budget.bytes = ROOM;
            if (mine != 0) telling.budget.owner = addCargo(telling.world, mine, 20);
            const EntityId other = addCargo(telling.world, theirs, letters);
            telling.tell();
            const bool went = telling.told.find(other, static_cast<uint32_t>(NetSchema::indexOf("Cargo"))) != nullptr;
            CHECK(telling.last.tooLarge == (went ? EntityId{} : other));
            CHECK(telling.last.entitiesDeferred == (went ? 0u : 1u));
            fullest = std::max<size_t>(fullest, telling.last.bytesWritten);
        }
        // A letter is a byte, so the longest label that goes leaves no room.
        CHECK(fullest == ROOM);
    }
}

TEST("what waits for a snapshot with more room is not said to be too large: beside another as large, beside a client's own that is still told its prefab, or a client's own beside the ends") {
    registerEngineNetTypes();
    NetSchema::replicate<Cargo>();
    constexpr size_t MOST = 100;
    // The first snapshot leaves one out, and the second has it.
    const auto waits = [](Telling& telling) {
        telling.tell();
        CHECK(telling.last.entitiesDeferred == 1);
        CHECK(!telling.last.tooLarge);
        telling.tell();
        CHECK(telling.last.entitiesDeferred == 0);
        CHECK(telling.last.entitiesWritten > 0);
    };

    Telling two;
    two.budget.bytes = MOST;
    addCargo(two.world, 1, MOST / 2);
    addCargo(two.world, 2, MOST / 2);
    waits(two);

    Telling spawned;
    spawned.budget.bytes = MOST;
    spawned.budget.owner = addCargo(spawned.world, 1, 0);
    spawned.world.add(spawned.budget.owner, NetSpawn{std::string(MOST / 2, 'x'), {}, {}});
    addCargo(spawned.world, 2, MOST / 2);
    waits(spawned);

    Telling ended;
    ended.budget.bytes = MOST;
    std::vector<EntityId> gone;
    for (uint32_t slot = 2; slot < 12; ++slot) gone.push_back(addCargo(ended.world, slot, 0));
    ended.tell();
    for (const EntityId entity : gone) ended.world.destroyEntity(entity);
    ended.budget.owner = addCargo(ended.world, 1, MOST - 20);
    waits(ended);
}

TEST("with more moving than a snapshot holds, none waits longer than all of them take, however late the client answers and however far apart their slots are") {
    registerEngineNetTypes();
    constexpr uint32_t MOVERS = 40;
    constexpr uint32_t ROUNDS = 100;
    for (const auto& [apart, late] : std::vector<std::pair<uint32_t, uint32_t>>{{1, 0}, {1, 20}, {200, 0}, {200, 20}}) {
        Telling telling;
        telling.budget.bytes = 256;
        std::vector<EntityId> movers;
        for (uint32_t i = 1; i <= MOVERS; ++i) {
            movers.push_back(telling.world.createEntityAt(i * apart));
            telling.world.add(movers.back(), Transform{});
        }
        std::vector<uint32_t> newest(MOVERS);  // The snapshot that last said each.
        uint32_t longest = 0;                  // How many went by until one was said again.
        size_t   fewest  = MOVERS;             // How many a snapshot said.
        for (uint32_t round = 1; round <= ROUNDS; ++round) {
            for (const EntityId mover : movers) telling.world.get<Transform>(mover).position.x += 1.0f;
            const std::vector<uint8_t> bytes = telling.say();
            if (round > late) telling.told.confirm(static_cast<uint16_t>(round - late));
            NetSnapshotOutline said;
            Vkm::Network::BitReader whole(bytes.data(), bytes.size());
            REQUIRE(outlineSnapshot(whole, 0, said));
            CHECK(telling.last.entitiesDeferred == MOVERS - said.described.size());
            fewest = std::min(fewest, said.described.size());
            for (const NetSnapshotOutline::Described& entity : said.described) {
                longest = std::max(longest, round - std::exchange(newest[entity.slot / apart - 1], round));
            }
        }
        for (const uint32_t last : newest) longest = std::max(longest, ROUNDS - last);
        REQUIRE(fewest < MOVERS);
        CHECK(longest <= (MOVERS + fewest - 1) / fewest);
    }
}

TEST("a component names the entity that took the slot of the one it named, in the snapshot that brings it") {
    registerEngineNetTypes();
    NetSchema::replicate<Aim>();
    Telling telling;
    Listener client;
    Scene& world = telling.world;
    const EntityId archer = addAt(world, 0.0f);
    const EntityId target = addAt(world, 1.0f);
    world.add(archer, Aim{target});
    client.take(telling.tell(), telling.tick);
    CHECK(client.astray(world) == 0);

    world.destroyEntity(target);
    const EntityId next = addAt(world, 2.0f);
    REQUIRE(next.slot() == target.slot());
    world.get<Aim>(archer).at = next;
    client.take(telling.tell(), telling.tick);
    CHECK(client.astray(world) == 0);
    CHECK(telling.say().size() <= 2);
}

TEST("a component names an entity that was told a snapshot after it, for lack of room") {
    registerEngineNetTypes();
    NetSchema::replicate<Cargo>();
    NetSchema::replicate<Aim>();
    Telling telling;
    Listener client;
    Scene& world = telling.world;
    telling.budget.bytes = 60;
    const EntityId archer = world.createEntityAt(1);
    world.add(archer, Aim{addCargo(world, 2, 50)});
    client.take(telling.tell(), telling.tick);
    CHECK(telling.last.entitiesDeferred == 1);
    CHECK(client.astray(world) == 1);
    for (int i = 0; i < 2; ++i) client.take(telling.tell(), telling.tick);
    CHECK(client.astray(world) == 0);
    CHECK(telling.say().size() <= 2);
}

TEST("a client has the server's world in the end, and what its components name, though far more changes than a snapshot holds, the time stands now and then, packets are lost and answers come late") {
    registerEngineNetTypes();
    NetSchema::replicate<Aim>();
    constexpr int BODIES = 120;
    for (const int standing : {0, 5}) {
        Telling telling;
        Listener client;
        Scene& world = telling.world;
        telling.budget.bytes = 600;  // The ends alone can take 456.
        Vkm::Engine::Math::Rng random(12);
        std::vector<EntityId> bodies;
        const auto any = [&]() -> EntityId& {
            return bodies[static_cast<size_t>(random.nextInt(0, static_cast<int>(bodies.size()) - 1))];
        };
        for (int i = 0; i < BODIES; ++i) {
            bodies.push_back(addAt(world, 0.0f));
            world.add(bodies.back(), Aim{any()});
        }

        std::vector<std::pair<uint32_t, uint16_t>> answers;  // When each comes, and the packet it confirms.
        for (uint32_t round = 1; round <= 400; ++round) {
            for (int i = 0; i < 20; ++i) {
                EntityId& body = any();
                const int what = random.nextInt(0, 3);
                if (what == 0) {
                    world.destroyEntity(body);
                    body = addAt(world, 0.0f);
                    world.add(body, Aim{body});
                    world.forEach<Aim>([&](EntityId, Aim& aim) { if (!world.isAlive(aim.at)) aim.at = body; });
                } else if (what == 1) {
                    if (world.has<Rigidbody>(body)) world.remove<Rigidbody>(body);
                    else                            world.add(body, Rigidbody{});
                } else if (what == 2) {
                    world.get<Aim>(body).at = any();
                } else {
                    world.get<Transform>(body).position.y += 1.0f;
                }
            }
            const std::vector<uint8_t> bytes = telling.say(random.nextInt(0, 9) < standing);
            for (size_t i = answers.size(); i-- > 0;) {
                if (answers[i].first > round) continue;
                telling.told.confirm(answers[i].second);
                answers.erase(answers.begin() + static_cast<std::ptrdiff_t>(i));
            }
            if (random.nextInt(0, 9) < 3) continue;
            client.take(bytes, telling.tick);
            answers.push_back({round + static_cast<uint32_t>(random.nextInt(1, 12)), telling.sequence});
        }

        // Quiet, over a link that loses nothing.
        for (int i = 0; i < 20; ++i) client.take(telling.tell(), telling.tick);
        CHECK(telling.last.bytesWritten <= 2);
        CHECK(client.apart(world) == 0);
        CHECK(client.astray(world) == 0);
    }
}

TEST("the server names an entity too large to send beside a player's own once, that player's end never has it, and one whose own is smaller does") {
    NetSchema::replicate<Cargo>();
    NetSchema::replicate<Freight>();
    Match match;
    Scene& server = match.server.scene();
    const std::string text(MAX_LIST_ELEMENTS, 'x');
    // Both of its components are as large as one may be.
    const std::string rest(MAX_COMPONENT_BYTES - 2 - text.size(), 'x');
    server.add(match.crates[0], Cargo{text, rest});
    server.add(match.crates[0], Freight{text, rest});
    server.add(match.walkers[0], Cargo{text, {}});
    match.playTwo(60, [&](int frame) {
        if (frame < 60) return;
        const auto has = [&](Game& end) { return end.scene().has<Freight>(end.scene().liveAt(match.crates[0].slot())); };
        CHECK(!has(match.client));
        CHECK(has(match.second));
    }, 1);
    CHECK(countInLog("is too large for a snapshot") == 1);
}
