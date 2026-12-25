// What a client shows of what the server says, and when: the others at the tick it draws, whole, and its own at once.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <vector>

#include <glm/glm.hpp>

#include "core/clock.h"
#include "ecs/component/animation/animation.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/scene/prefab.h"
#include "net/latency/timing.h"
#include "net/net_session.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

namespace ShownPlay {

using namespace Vkm::Engine;

// The frame in which the server last changed something, and an entity it names.
struct Said {
    uint32_t frame = 0;
    EntityId of;
};

struct Marked {
    bool on = true;
};

struct Charge {
    uint32_t left = 0;
};

// A platform that each end moves by the world's clock.
struct ByClock : Behavior<ByClock> {
    void onFixedUpdate(float) override {
        const double lap = std::fmod(worldTime(), static_cast<double>(path.duration()));
        get<Transform>().position = path.valueAt(static_cast<float>(lap));
    }

    static inline AnimationTrack<glm::vec3> path;
};

} // namespace ShownPlay

VKM_REFLECT_BEGIN(::ShownPlay::Said)
    VKM_F(frame)
    VKM_F(of)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::ShownPlay::Marked)
    VKM_F(on)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::ShownPlay::Charge)
    VKM_F(left)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ShownPlay::ByClock)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace ShownPlay;
namespace Physics = Vkm::Physics;

namespace {

constexpr int LAG = 10;  // Frames that a packet is on its way.

constexpr int LAG_TURNS = 2 * 2 * LAG;  // Each of the two ends pumps the relay twice a frame.

constexpr int SECOND = static_cast<int>(TICK_RATE);

constexpr float STRIDE = 0.05f;  // How far the server moves a runner in a frame, in meters.

const float ROUNDED = Quantize::POSITION_STEP / STRIDE;  // How many frames of a runner the wire's rounding can make.

// A crate that the server moves by a stride a frame, so its place says which frame a client draws.
void run(Match& match, EntityId crate, int frame) {
    Scene& server = match.server.scene();
    bodyOf(server, crate).motion = Physics::Motion::Kinematic;
    server.get<Transform>(crate).position.x = STRIDE * static_cast<float>(frame);
    server.get<Said>(crate).frame = static_cast<uint32_t>(frame);
}

float drawnFrame(Match& match, EntityId crate) {
    Scene& client = match.client.scene();
    return positionOf(client, client.liveAt(crate.slot())).x / STRIDE;
}

template <typename T>
const T* clientCopy(Match& match, EntityId entity) {
    Scene& client = match.client.scene();
    return client.tryGet<T>(client.liveAt(entity.slot()));
}

// Every crate and character gets a Said, as a prefab gives it.
void laySaid(Scene& scene) {
    std::vector<EntityId> bodies;
    scene.forEach<Rigidbody>([&](EntityId id, const Rigidbody& body) {
        if (body.motion != Physics::Motion::Static) bodies.push_back(id);
    });
    for (const EntityId id : bodies) scene.add(id, Said{});
}

// Gives them a Charge too.
void layCharged(Scene& scene) {
    laySaid(scene);
    std::vector<EntityId> bodies;
    scene.forEach<Said>([&](EntityId id, const Said&) { bodies.push_back(id); });
    for (const EntityId id : bodies) scene.add(id, Charge{});
}

// How the first player's character rode a platform through LAG.
struct Ride {
    int       fell  = 0;    // How often an end did not have it standing on the platform.
    glm::vec3 there{0.0f};  // The furthest that the server had it from its place on the platform, along each axis.
    glm::vec3 drawn{0.0f};  // The furthest that the client drew it from there.
    int       again = 0;    // The ticks that the client ran again.
};

// The platform goes @p way in four seconds and back in four, moved by the server's Animation or by each end's clock.
Ride ride(const glm::vec3& way, bool byClock) {
    const glm::vec3 half{1.0f, 0.25f, 1.0f};
    const glm::vec3 start{-2.0f, half.y, 0.0f};  // Under the first player's character.
    AnimationTrack<glm::vec3> path;
    path.addKeyframe(0.0f, start);
    path.addKeyframe(4.0f, start + way);
    path.addKeyframe(8.0f, start);

    EntityId platform;
    Match match([&](Scene& scene) {
        platform = addBody(scene, start, box(half), Physics::Motion::Kinematic);
        if (byClock) {
            ByClock::path = path;
            scene.add(platform, NetLocal{});
            addBehavior<ByClock>(scene, platform);
        } else {
            scene.add(platform, Animation{}).position = path;
        }
        scene.forEach<CharacterController, Transform>([&](EntityId, const CharacterController&, Transform& at) {
            at.position.y += 2.0f * half.y;
        });
    });
    const EntityId  rider = match.walkers[0];
    const glm::vec3 place = positionOf(match.client.scene(), rider) - start;
    if (!byClock) {
        // As if the server had run for so long when the client came.
        match.server.scene().get<Animation>(platform).time = 2.0f;
        match.server.scene().get<Transform>(rider).position += 0.5f * way;
    }

    Ride ridden;
    const auto look = [&](Scene& scene, glm::vec3& most) {
        const EntityId on = scene.liveAt(platform.slot());
        const EntityId by = scene.liveAt(rider.slot());
        ridden.fell += scene.get<CharacterController>(by).groundEntity != on;
        most = glm::max(most, glm::abs(positionOf(scene, by) - positionOf(scene, on) - place));
    };
    Relay relay(match.port, {}, LAG_TURNS);
    // Three seconds to join and to come down on it, and then a lap.
    match.play(11 * SECOND, [&](int frame) {
        if (frame == 3 * SECOND) Walker::replayed = 0;
        if (frame < 3 * SECOND) return;
        look(match.server.scene(), ridden.there);
        look(match.client.scene(), ridden.drawn);
    }, &relay);
    ridden.again = Walker::replayed;
    return ridden;
}

} // namespace

TEST("a component, one taken off and an entity made or destroyed show in the frame that draws their tick, through lag, jitter and loss") {
    NetSchema::replicate<Said>();
    NetSchema::replicate<Marked>();
    Match match(laySaid);
    const EntityId runner = match.crates[2];
    Relay relay(match.port, [](size_t index, bool up, std::vector<uint8_t>&) {
        return up || index < 60 || index % 2 == 0;
    }, LAG_TURNS);

    const auto isOn = [](uint32_t frame) { return (frame / 16) % 2 == 1; };
    EntityId guest;
    int looks = 0, early = 0, late = 0, apart = 0;
    match.play(8 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        run(match, runner, frame);
        if (isOn(static_cast<uint32_t>(frame)) != server.has<Marked>(runner)) {
            if (server.has<Marked>(runner)) {
                server.remove<Marked>(runner);
                server.destroyEntity(guest);
            } else {
                server.add(runner, Marked{});
                guest = server.createEntity();
                server.add(guest, Transform{});
            }
        }
        relay.stall(frame % 11 < 3);
        if (frame < 3 * SECOND) return;

        ++looks;
        const Said*  said  = clientCopy<Said>(match, runner);
        const float  drawn = drawnFrame(match, runner);
        REQUIRE(said);
        early += static_cast<float>(said->frame) > drawn + ROUNDED;
        // One comes for each frame, and every other is lost.
        late  += drawn - static_cast<float>(said->frame) > 2.0f + ROUNDED;
        const bool on = isOn(said->frame);
        apart += (clientCopy<Marked>(match, runner) != nullptr) != on;
        apart += match.client.scene().isAlive(match.client.scene().liveAt(guest.slot())) != on;
    }, &relay);

    REQUIRE(looks > 0);
    CHECK(early == 0);
    CHECK(late == 0);
    CHECK(apart == 0);
}

TEST("an entity in the slot of one that ended is made once, in the frame that draws its tick, and until then the slot shows the old one and names nothing new") {
    NetSchema::replicate<Said>();
    Match match(laySaid);
    Relay relay(match.port, {}, LAG_TURNS);
    const EntityId runner = match.crates[2];
    const EntityId old    = match.crates[0];
    const int turns = 3 * SECOND;
    const glm::vec3 far(9.0f, 0.5f, 9.0f);
    EntityId           next;
    std::set<uint64_t> seen;
    int wrong = 0, misnamed = 0, slid = 0;
    match.play(5 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        run(match, runner, frame);
        if (frame == turns) {
            server.destroyEntity(old);
            next = addCrate(server, far);
            server.add(next, Said{static_cast<uint32_t>(frame), {}});
            // The player's own character names it, and is told at once.
            server.get<Said>(match.walkers[0]).of = next;
            REQUIRE(next.slot() == old.slot());
        }
        if (frame < 2 * SECOND) return;

        const EntityId here  = client.liveAt(old.slot());
        const uint32_t shown = clientCopy<Said>(match, runner)->frame;
        const bool     isNew = shown >= static_cast<uint32_t>(turns);
        REQUIRE(here);
        seen.insert(static_cast<uint64_t>(here.generation()) << 32 | here.slot());
        wrong += (client.get<Said>(here).frame == static_cast<uint32_t>(turns)) != isNew;
        slid  += isNew && glm::length(positionOf(client, here) - far) > 0.1f;
        const EntityId named = clientCopy<Said>(match, match.walkers[0])->of;
        misnamed += named && (!isNew || named != here);
    }, &relay);

    CHECK(seen.size() == 2);
    CHECK(wrong == 0);
    CHECK(slid == 0);
    CHECK(misnamed == 0);
    CHECK(clientCopy<Said>(match, match.walkers[0])->of);
}

TEST("two entities made at one tick that name each other both do from the first frame they are in") {
    NetSchema::replicate<Said>();
    Match match;
    Relay relay(match.port, {}, LAG_TURNS);
    EntityId one, two;
    int looks = 0, unnamed = 0;
    match.play(4 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        if (frame == 2 * SECOND) {
            one = server.createEntity();
            two = server.createEntity();
            server.add(one, Said{1, two});
            server.add(two, Said{2, one});
        }
        if (!one) return;
        const EntityId first  = client.liveAt(one.slot());
        const EntityId second = client.liveAt(two.slot());
        if (!first && !second) return;
        ++looks;
        REQUIRE(first);
        REQUIRE(second);
        unnamed += client.get<Said>(first).of != second || client.get<Said>(second).of != first;
    }, &relay);

    CHECK(looks > 0);
    CHECK(unnamed == 0);
}

TEST("the player's own character is told of at once, as far ahead of the others as this end draws behind") {
    NetSchema::replicate<Said>();
    Match match(laySaid);
    const EntityId runner = match.crates[2];
    const float behind = NET_SNAPSHOTS_BEHIND * TICK_RATE / snapshotRate(TICK_RATE);
    int looks = 0, late = 0;
    match.play(3 * SECOND, [&](int frame) {
        run(match, runner, frame);
        match.server.scene().get<Said>(match.walkers[0]).frame = static_cast<uint32_t>(frame);
        if (frame < SECOND) return;
        ++looks;
        const auto own = static_cast<float>(clientCopy<Said>(match, match.walkers[0])->frame);
        // The clock that it draws by only nears that.
        late += own - drawnFrame(match, runner) < behind - 1.0f - ROUNDED;
    });

    REQUIRE(looks > 0);
    CHECK(late == 0);
}

TEST("a body that this end simulated for a while goes back to what the server says of it, whenever that was said, however long it was and over a link that loses") {
    // Each crate is told of once, some frames before or after this end begins to simulate it.
    for (int run = -4; run < 20; ++run) {
        const bool isFar = run >= 8;
        const int  after = isFar ? run - 12 : run;
        const int  told  = 2 * SECOND - (isFar ? LAG : 0);
        NetSchema::clear();
        NetSchema::replicate<Said>();
        NetSchema::replicate<Charge>(NetSchema::Predicted);
        Match match(layCharged);
        Relay relay(match.port, [](size_t index, bool, std::vector<uint8_t>&) {
            return index < 60 || index % 3 != 0;
        }, LAG_TURNS);
        const std::vector<EntityId>& crates = match.crates;
        match.play(5 * SECOND, [&](int frame) {
            Scene& server = match.server.scene();
            Scene& client = match.client.scene();
            if (frame == told) {
                for (const EntityId crate : crates) {
                    server.get<Charge>(crate).left = 7;
                    server.get<Transform>(crate).position.z -= 1.0f;
                    Rigidbody::markTeleport(bodyOf(server, crate));
                }
                server.remove<Charge>(crates[2]);
            }
            for (int i = 0; i < 3; ++i) {
                const EntityId here = client.liveAt(crates[i].slot());
                const int begun     = 2 * SECOND + after + i;
                // For half a second longer each, so that they do not go back in one tick.
                if (frame < begun || frame >= begun + 10 + i * SECOND / 2) continue;
                match.clientNet().lease(client, {here});
                client.getOrAdd<Charge>(here).left = 99;
                client.get<Transform>(here).position.z -= STRIDE;
            }
            if (frame < 5 * SECOND) return;
            for (const EntityId crate : crates) {
                const Charge* charge = clientCopy<Charge>(match, crate);
                CHECK((charge != nullptr) == server.has<Charge>(crate));
                if (charge) CHECK(charge->left == 7);
                CHECK_NEAR(positionOf(client, client.liveAt(crate.slot())), positionOf(server, crate), 0.01f);
            }
        }, isFar ? &relay : nullptr);
    }
}

TEST("a body this end simulates ends as the server's end of it comes and stays ended, and one whose end has come is not simulated any more") {
    NetSchema::replicate<Said>();
    Match match(laySaid);
    Relay relay(match.port, {}, LAG_TURNS);
    const EntityId simulated = match.crates[0];
    const EntityId drawn     = match.crates[1];
    const auto ends = static_cast<uint32_t>(2 * SECOND);
    int before = 0, after = 0, waits = 0;
    match.play(4 * SECOND, [&](int frame) {
        Scene& server  = match.server.scene();
        Scene& client  = match.client.scene();
        const auto now = static_cast<uint32_t>(frame);
        // In every snapshot, so that those not shown yet still name it.
        if (now < ends) server.get<Said>(simulated).frame = now;
        server.get<Said>(match.walkers[0]).frame = now;
        if (now == ends) {
            server.destroyEntity(simulated);
            server.destroyEntity(drawn);
        }
        if (frame < SECOND) return;

        const EntityId mine   = client.liveAt(simulated.slot());
        const EntityId theirs = client.liveAt(drawn.slot());
        if (clientCopy<Said>(match, match.walkers[0])->frame < ends) {
            ++before;
            match.clientNet().lease(client, {mine});
            CHECK(match.clientNet().simulates(client, mine));
            return;
        }
        ++after;
        CHECK(!mine);
        if (!theirs) return;
        ++waits;
        match.clientNet().lease(client, {theirs});
        CHECK(!match.clientNet().simulates(client, theirs));
    }, &relay);

    CHECK(before > 0);
    CHECK(waits > 0);
    CHECK(after > waits);
}

TEST("a fixed prop stands where it was put while its slot belongs to one that moves before and after it, and each of those moves from its first frame") {
    openProject();
    const auto addPost = [](Scene& scene, const glm::vec3& at) {
        return addBody(scene, at, box(glm::vec3(0.5f)), Physics::Motion::Static);
    };
    {
        World author;
        REQUIRE(Prefab::save(author.scene, addPost(author.scene, glm::vec3(0.0f)), "prefabs/post.json", author.resources));
    }
    NetSchema::replicate<Said>();
    Transform spot;
    spot.position = {9.0f, 0.5f, 9.0f};
    EntityId inSlot;
    Match match([&](Scene& scene) { inSlot = addPost(scene, spot.position); });
    Relay relay(match.port, {}, LAG_TURNS);
    const uint32_t slot = inSlot.slot();
    int props = 0, astray = 0, movers = 0, stuck = 0;
    match.play(5 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        // One of the loaded world, one that moves, a spawned one, and one that moves again.
        if (frame % SECOND == 0 && frame > SECOND) {
            server.destroyEntity(inSlot);
            if (frame == 3 * SECOND) {
                inSlot = match.serverNet().instantiateShared(server, match.server.resources(), "prefabs/post.json", spot);
            } else {
                inSlot = addCrate(server, spot.position);
                server.add(inSlot, Said{});
            }
            REQUIRE(inSlot.slot() == slot);
        }
        if (server.has<Said>(inSlot)) run(match, inSlot, frame);

        const EntityId here = client.liveAt(slot);
        // A spawned one is built at the end of the frame that it comes in.
        if (!client.has<Transform>(here)) return;
        if (const Said* said = client.tryGet<Said>(here)) {
            ++movers;
            stuck += std::abs(static_cast<float>(said->frame) - drawnFrame(match, inSlot)) > 1.0f + ROUNDED;
        } else {
            ++props;
            astray += glm::distance(positionOf(client, here), spot.position) > 0.01f;
        }
    }, &relay);

    CHECK(props > 2 * SECOND);
    CHECK(astray == 0);
    CHECK(movers > SECOND);
    CHECK(stuck == 0);
}

TEST("a body that has not moved since the scene file put it there stays exactly there, and one that moves goes where the server has it") {
    // Not on the grid of the wire, so what a snapshot says of it is a little off.
    const glm::vec3 spot{6.1234f, 0.5432f, -3.4321f};
    const glm::quat turned = glm::normalize(glm::quat(0.9f, 0.1f, 0.3f, 0.2f));
    EntityId door;
    Match match([&](Scene& scene) {
        door = addCrate(scene, spot);
        bodyOf(scene, door).motion = Physics::Motion::Kinematic;
        scene.get<Transform>(door).rotation = turned;
    });
    int off = 0;
    match.play(4 * SECOND, [&](int frame) {
        Transform& server = match.server.scene().get<Transform>(door);
        const Transform* client = clientCopy<Transform>(match, door);
        if (frame < 2 * SECOND) off += client->position != spot || client->rotation != turned;
        else if (frame < 3 * SECOND) server.position.y += 0.01f;
        if (frame == 4 * SECOND - 1) CHECK_NEAR(client->position, server.position, Quantize::POSITION_STEP);
    });
    CHECK(off == 0);
}

TEST("a client shows a platform where the server's Animation has it, and plays the one on a part of a prefab by its own start") {
    // A meter a second, and no lap ends.
    Animation ride;
    ride.position.addKeyframe(0.0f, {0.0f, 1.0f, 9.0f});
    ride.position.addKeyframe(20.0f, {20.0f, 1.0f, 9.0f});
    const auto addRide = [&](Scene& scene) {
        const EntityId id = addBody(scene, {0.0f, 1.0f, 9.0f}, box(glm::vec3(0.5f)), Physics::Motion::Kinematic);
        scene.add(id, ride);
        return id;
    };
    EntityId platform, part;
    Match match([&](Scene& scene) {
        platform = addRide(scene);
        const EntityId root = scene.createEntity();
        Transform aside;
        aside.position.z = 3.0f;
        scene.add(root, aside);
        scene.add(root, PrefabInstance{});
        part = addRide(scene);
        HierarchyOperations::setParent(scene, part, root);
    });
    // As if the server had run for so long when the client came.
    const float ahead = 2.0f;
    for (const EntityId id : {platform, part}) match.server.scene().get<Animation>(id).time = ahead;

    const auto behind = [&](EntityId id) {
        return positionOf(match.server.scene(), id).x - clientCopy<Transform>(match, id)->position.x;
    };
    int looks  = 0;
    float most = 0.0f;
    match.play(4 * SECOND, [&](int frame) {
        if (frame < SECOND) return;
        ++looks;
        most = std::max(most, std::abs(behind(platform)));
        CHECK_NEAR(behind(part), ahead, 0.5f * ahead);
    });

    REQUIRE(looks > 0);
    CHECK(most > 0.0f);
    // The delay that it draws by, and as much again.
    CHECK(most < 2.0f * NET_SNAPSHOTS_BEHIND / snapshotRate(TICK_RATE));
    CHECK(clientCopy<Animation>(match, platform)->time == 0.0f);
}

TEST("a player's character rides a platform that the server's Animation moves along, at both ends through lag, and is drawn no further from its place on it than the platform goes in that lag") {
    const Ride along = ride({4.0f, 0.0f, 0.0f}, false);
    CHECK(along.fell == 0);
    CHECK(along.there.x < 0.1f);
    // It goes a meter a second, and is drawn late by the round trip and by what the session adds.
    const float rate = static_cast<float>(TICK_RATE);
    CHECK(along.drawn.x < static_cast<float>(historyTicks(TICK_RATE, 2.0f * LAG / rate)) / rate);
}

TEST("a lift carries a player's character at both ends through lag, with no tick run again, moved by the server's Animation or by each end's worldTime") {
    for (const bool byClock : {false, true}) {
        const Ride lift = ride({0.0f, 4.0f, 0.0f}, byClock);
        CHECK(lift.fell == 0);
        // The turns at its ends jolt it at the server too.
        CHECK(lift.drawn.y < lift.there.y + Quantize::POSITION_STEP);
        CHECK(lift.again == 0);
    }
}

TEST("a snapshot that does not decode to its end leaves nothing of what it said") {
    NetSchema::replicate<Said>();
    Match match([](Scene& scene) {
        // Past the characters in the snapshot's order.
        for (int i = 0; i < 4; ++i) addCrate(scene, {8.0f, 0.5f, -6.0f + 2.0f * static_cast<float>(i)});
        laySaid(scene);
    });
    bool cut = false, wasCut = false;
    Relay relay(match.port, [&](size_t, bool up, std::vector<uint8_t>& bytes) {
        if (up || !cut) return true;
        bytes.resize(bytes.size() - 8);
        wasCut = true;
        return true;
    });
    uint32_t before = 0;
    int looks = 0;
    match.play(3 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        server.forEach<Said>([&](EntityId, Said& said) { said.frame = static_cast<uint32_t>(frame); });
        const uint32_t own = clientCopy<Said>(match, match.walkers[0])->frame;
        if (wasCut) {
            ++looks;
            CHECK(own == before);
        }
        cut    = frame > SECOND && frame % 20 < 2;
        wasCut = false;
        before = own;
    }, &relay);

    CHECK(looks > 5);
    CHECK(countInLog("A snapshot did not decode") == 1);
}

TEST("after a silence and a long frame every snapshot that came is shown, in order") {
    NetSchema::replicate<Said>();
    Match match(laySaid);
    Relay relay(match.port);
    const EntityId runner = match.crates[2];
    const int from   = 2 * SECOND;
    const int silent = 12;
    EntityId changing = match.crates[0];
    const uint32_t slot = changing.slot();
    match.play(3 * SECOND, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        run(match, runner, frame);
        relay.stall(frame >= from && frame < from + silent);
        // Three entities in one slot, each in snapshots that come in one go.
        if (frame == from + 2 || frame == from + 6) {
            server.destroyEntity(changing);
            changing = addCrate(server, {static_cast<float>(frame - from), 0.5f, 9.0f});
            server.add(changing, Said{static_cast<uint32_t>(frame), {}});
            REQUIRE(changing.slot() == slot);
        }
        if (frame == from + silent) match.client.clock().requestStep(silent);
        if (frame != from + silent + 1) return;
        const EntityId here = client.liveAt(slot);
        REQUIRE(here);
        CHECK(client.get<Said>(here).frame == static_cast<uint32_t>(from + 6));
        CHECK_NEAR(positionOf(client, here).x, 6.0f, 0.1f);
        CHECK(client.count<Said>() == server.count<Said>());
        const auto shown = static_cast<float>(clientCopy<Said>(match, runner)->frame);
        CHECK(shown <= drawnFrame(match, runner) + ROUNDED);
        CHECK(shown > static_cast<float>(from + silent - 4));
    }, &relay);
}
