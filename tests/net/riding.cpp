// A player on ground that moves: where each end has the character, and where the server judges its shots from.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/animation/animation.h"
#include "ecs/component/net/net_local.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "input/input_command.h"
#include "net/net_session.h"
#include "net/wire/quantize.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/lockstep.h"
#include "harness/match.h"

namespace RidingPlay {

using namespace Vkm::Engine;

// A platform that each end moves by the world's clock.
struct ByClock : Behavior<ByClock> {
    void onFixedUpdate(float) override {
        const double lap = std::fmod(worldTime(), static_cast<double>(path.duration()));
        get<Transform>().position = path.valueAt(static_cast<float>(lap));
    }

    static inline AnimationTrack<glm::vec3> path;
};

// How the target and the platform lie from the shooter.
struct View {
    glm::vec3 target;
    glm::vec3 platform;
};

// Notes, by the frame that each command says it was made in, how the server judges a shot in it.
struct Aimer : Behavior<Aimer> {
    void onFixedUpdate(float) override {
        const InputCommand& made = command();
        int frame = 0;
        if (made.payloadSize != sizeof frame) return;
        std::memcpy(&frame, made.payload.data(), sizeof frame);
        const NetSession::Rewind rewound = net().rewind(entity());
        // A repeat stands in for a command not yet heard, with the last one's payload.
        judged.emplace(frame, look(scene()));
    }

    static View look(Scene& in) {
        const auto at = [&](EntityId of) { return in.get<Transform>(in.liveAt(of.slot())).position; };
        return {at(target) - at(shooter), at(platform) - at(shooter)};
    }

    static inline EntityId shooter, target, platform;
    static inline std::map<int, View> judged;
};

// Pulled down by next to nothing once it is off the ground.
struct Floater : Behavior<Floater> {
    void onFixedUpdate(float) override {
        const bool flies = get<CharacterController>().airborne;
        get<Rigidbody>().gravityScale = flies ? 0.05f : 1.0f;
    }
};

} // namespace RidingPlay

VKM_BEHAVIOR(::RidingPlay::ByClock)
VKM_REFLECT_END()

VKM_BEHAVIOR(::RidingPlay::Aimer)
VKM_REFLECT_END()

VKM_BEHAVIOR(::RidingPlay::Floater)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace RidingPlay;
namespace Physics = Vkm::Physics;
using Vkm::Platform::Key;

namespace {

constexpr int LAG = 10;  // Frames that a packet is on its way.

constexpr int LAG_TURNS = 2 * 2 * LAG;  // Each of the two ends pumps the relay twice a frame.

constexpr int SECOND = static_cast<int>(TICK_RATE);

const glm::vec3 HALF{1.0f, 0.25f, 1.0f};  // Of a platform that carries one player.

const glm::vec3 START{-2.0f, HALF.y, 0.0f};  // Under the first player's character.

// There in @p seconds and back in as many.
AnimationTrack<glm::vec3> shuttle(const glm::vec3& way, float seconds) {
    AnimationTrack<glm::vec3> path;
    path.addKeyframe(0.0f, START);
    path.addKeyframe(seconds, START + way);
    path.addKeyframe(2.0f * seconds, START);
    return path;
}

void liftWalkers(Scene& scene, float by) {
    scene.forEach<CharacterController, Transform>([&](EntityId, const CharacterController&, Transform& at) {
        at.position.y += by;
    });
}

// A platform of @p parts that the server's Animation moves along @p way for longer than a test looks, with the first player's character standing @p up above the floor.
Match::Furnish sailing(EntityId& platform, std::vector<ColliderPart> parts, const glm::vec3& way, float seconds, float up) {
    return [&platform, parts = std::move(parts), way, seconds, up](Scene& scene) {
        platform = addBody(scene, START, parts.front(), Physics::Motion::Kinematic);
        scene.get<Collider>(platform).parts = parts;
        scene.add(platform, Animation{}).position = shuttle(way, seconds);
        liftWalkers(scene, up);
    };
}

// A loose platform over the floor that nothing holds up, as one afloat, with the first player's character on it, who is too light to sink it.
Match::Furnish afloat(EntityId& platform, const glm::vec3& velocity) {
    return [&platform, velocity](Scene& scene) {
        constexpr float UP = 1.0f;
        platform = addBody(scene, START + glm::vec3(0.0f, UP, 0.0f), box(HALF));
        Rigidbody& body     = scene.get<Rigidbody>(platform);
        body.mass           = 1.0e6f;
        body.gravityScale   = 0.0f;
        body.linearDamping  = 0.0f;
        body.linearVelocity = velocity;
        liftWalkers(scene, UP + 2.0f * HALF.y);
    };
}

// Where @p rider is on the platform, along the axes of the world.
glm::vec3 placeOn(Scene& scene, EntityId platform, EntityId rider) {
    const auto at = [&](EntityId of) { return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, scene.liveAt(of.slot()))[3]); };
    return at(rider) - at(platform);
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
    const AnimationTrack<glm::vec3> path = shuttle(way, 4.0f);
    EntityId platform;
    Match match([&](Scene& scene) {
        platform = addBody(scene, START, box(HALF), Physics::Motion::Kinematic);
        if (byClock) {
            ByClock::path = path;
            scene.add(platform, NetLocal{});
            addBehavior<ByClock>(scene, platform);
        } else {
            scene.add(platform, Animation{}).position = path;
        }
        liftWalkers(scene, 2.0f * HALF.y);
    });
    const EntityId  rider = match.walkers[0];
    const glm::vec3 place = positionOf(match.client.scene(), rider) - START;
    if (!byClock) {
        // As if the server had run for so long when the client came. The look begins before its first turn.
        match.server.scene().get<Animation>(platform).time = 0.5f;
        match.server.scene().get<Transform>(rider).position += 0.125f * way;
    }

    Ride ridden;
    const auto look = [&](Scene& scene, glm::vec3& most) {
        const EntityId on = scene.liveAt(platform.slot());
        const EntityId by = scene.liveAt(rider.slot());
        ridden.fell += scene.get<CharacterController>(by).groundEntity != on;
        most = glm::max(most, glm::abs(placeOn(scene, platform, rider) - place));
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

// The furthest that the server judged the target or the platform from where the shooter saw it, from the shooter's own place on that platform.
float worstAim(Match::Furnish furnish, bool jumps) {
    Aimer::judged.clear();
    Match match(std::move(furnish));
    Aimer::shooter = match.walkers[0];
    Aimer::target  = match.walkers[1];
    addBehavior<Aimer>(match.server.scene(), Aimer::shooter);
    Relay relay(match.port, {}, LAG_TURNS);
    REQUIRE(match.client.join(relay.address(), TICK_RATE));
    std::map<int, View> seen;
    runLockstep({&match.server, &match.client, &match.second}, 5 * SECOND, [&](int frame) {
        // The first player's character is the shooter's, so the second one comes later.
        if (frame == SECOND) REQUIRE(match.second.join(loopback(match.port), TICK_RATE));
        if (jumps && frame == 4 * SECOND) match.hold(Key::Space);
        // What the player sees now is what the next frame's command is made from.
        const int next = frame + 1;
        uint8_t said[sizeof next];
        std::memcpy(said, &next, sizeof next);
        REQUIRE(match.client.engine().input().setPayload(said, sizeof said));
        if (frame >= 3 * SECOND) seen[next] = Aimer::look(match.client.scene());
    }, &relay);

    float worst = 0.0f;
    int shots   = 0;
    for (const auto& [frame, view] : seen) {
        const auto judged = Aimer::judged.find(frame);
        if (judged == Aimer::judged.end()) continue;
        worst = std::max(worst, glm::length(judged->second.target - view.target));
        worst = std::max(worst, glm::length(judged->second.platform - view.platform));
        ++shots;
    }
    REQUIRE(shots > SECOND);
    return worst;
}

} // namespace

TEST("a platform carries a player's character along and up at both ends, through lag, also one who joined on it") {
    const Ride along = ride({4.0f, 0.0f, 0.0f}, false);
    CHECK(along.fell == 0);
    CHECK(along.there.x < 0.1f);
    // A turn takes the character from trailing the platform on one side to the other. Ticks that the client runs again across the turn can do so twice.
    CHECK(along.drawn.x < 3.0f * along.there.x);

    for (const bool byClock : {false, true}) {
        std::printf("  by the clock: %d\n", byClock);
        const Ride lift = ride({0.0f, 4.0f, 0.0f}, byClock);
        CHECK(lift.fell == 0);
        // The turns at its ends jolt it at the server too.
        CHECK(lift.drawn.y < lift.there.y + Quantize::POSITION_STEP);
        CHECK(lift.again == 0);
    }
}

TEST("a rider of a platform that turns is not run again and again, also where that is below a parent stretched on one axis") {
    for (const float stretch : {1.0f, 3.0f}) {
        EntityId platform;
        Match match([&](Scene& scene) {
            const EntityId base = scene.createEntity();
            scene.add(base, Transform{{}, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), {1.0f, 1.0f, stretch}});
            // Its middle is beside the first player's character.
            platform = addBody(scene, START - glm::vec3(0.5f, 0.0f, 0.0f), box({1.5f, HALF.y, 1.5f}), Physics::Motion::Kinematic);
            HierarchyOperations::setParent(scene, platform, base);
            AnimationTrack<glm::quat>& turn = scene.add(platform, Animation{}).rotation;
            for (int quarter = 0; quarter <= 4; ++quarter) {
                turn.addKeyframe(2.0f * float(quarter), glm::angleAxis(glm::radians(90.0f * float(quarter)), glm::vec3(0.0f, 1.0f, 0.0f)));
            }
            liftWalkers(scene, 2.0f * HALF.y);
        });
        Relay relay(match.port, {}, LAG_TURNS);
        match.play(8 * SECOND, [&](int frame) {
            if (frame == 3 * SECOND) Walker::replayed = 0;
        }, &relay);
        std::printf("  stretch %.0f: %d ticks run again\n", stretch, Walker::replayed);
        CHECK(match.server.scene().get<CharacterController>(match.walkers[0]).groundEntity == platform);
        // One correction runs the ticks of the lag again.
        CHECK(Walker::replayed <= 3 * 2 * LAG);
    }
}

TEST("a rider is where the server has it on the platform after that was flat for a while, and after the server put it on another deck") {
    const ColliderPart upper = box({HALF.x, 0.1f, HALF.z}, {0.0f, 3.0f, 0.0f});
    for (const bool flat : {true, false}) {
        std::printf("  flat: %d\n", flat);
        EntityId platform;
        std::vector<ColliderPart> parts{box(HALF)};
        if (!flat) parts.push_back(upper);
        Match match(sailing(platform, parts, {0.0f, 0.0f, 8.0f}, 8.0f, flat ? 2.0f * HALF.y : HALF.y + 3.1f));
        const EntityId rider = match.walkers[0];
        Relay relay(match.port, {}, LAG_TURNS);
        match.play(7 * SECOND, [&](int frame) {
            Scene& server = match.server.scene();
            const bool changes = frame == 4 * SECOND;
            if (flat && changes)                     server.get<Transform>(platform).scale = {1.0f, 0.0f, 1.0f};
            if (flat && frame == 4 * SECOND + 30)    server.get<Transform>(platform).scale = glm::vec3(1.0f);
            if (!flat && changes)                    server.get<Transform>(rider).position.y -= 2.85f;
        }, &relay);
        const glm::vec3 there = placeOn(match.server.scene(), platform, rider);
        const glm::vec3 here  = placeOn(match.client.scene(), platform, rider);
        std::printf("  there %.3f %.3f %.3f, here %.3f %.3f %.3f\n", there.x, there.y, there.z, here.x, here.y, here.z);
        CHECK(glm::length(here - there) < 0.1f);
    }
}

TEST("a rider who stands on loose cargo of a platform is where the server has it, also where both are parts of what stands turned") {
    for (const float turned : {0.0f, 90.0f}) {
        EntityId platform, cargo;
        Match match([&](Scene& scene) {
            const EntityId root  = scene.createEntity();
            const glm::quat turn = glm::angleAxis(glm::radians(turned), glm::vec3(0.0f, 1.0f, 0.0f));
            scene.add(root, Transform{START, turn, glm::vec3(1.0f)});
            platform = addBody(scene, glm::vec3(0.0f), box(HALF), Physics::Motion::Kinematic);
            cargo    = addBody(scene, {0.0f, HALF.y + 0.2f, 0.0f}, box({0.4f, 0.2f, 0.4f}));
            for (const EntityId part : {platform, cargo}) HierarchyOperations::setParent(scene, part, root);
            AnimationTrack<glm::vec3>& path = scene.add(platform, Animation{}).position;
            path.addKeyframe(0.0f, glm::vec3(0.0f));
            path.addKeyframe(8.0f, glm::inverse(turn) * glm::vec3(0.0f, 0.0f, 16.0f));
            liftWalkers(scene, 2.0f * HALF.y + 0.4f);
        });
        Relay relay(match.port, {}, LAG_TURNS);
        match.play(7 * SECOND, [](int) {}, &relay);
        for (const EntityId of : {match.walkers[0], cargo}) {
            const glm::vec3 there = placeOn(match.server.scene(), platform, of);
            const glm::vec3 here  = placeOn(match.client.scene(), platform, of);
            std::printf("  turned %.0f: there %.3f %.3f %.3f, here %.3f %.3f %.3f\n", turned, there.x, there.y, there.z, here.x, here.y, here.z);
            CHECK(glm::length(here - there) < 0.1f);
        }
    }
}

TEST("a player who pushes another one on a moving platform is drawn where the server has them on it, and never inside the other") {
    EntityId platform;
    Match match([&](Scene& scene) {
        platform = addBody(scene, START, box({6.0f, HALF.y, HALF.z}), Physics::Motion::Kinematic);
        scene.add(platform, Animation{}).position = shuttle({20.0f, 0.0f, 0.0f}, 10.0f);
        liftWalkers(scene, 2.0f * HALF.y);
    });
    const EntityId pusher = match.walkers[0];
    const EntityId other  = match.walkers[1];
    Relay relay(match.port, {}, LAG_TURNS);
    REQUIRE(match.client.join(relay.address(), TICK_RATE));
    float off = 0.0f, apart = 1.0f;
    runLockstep({&match.server, &match.client, &match.second}, 8 * SECOND, [&](int frame) {
        if (frame == SECOND) REQUIRE(match.second.join(loopback(match.port), TICK_RATE));
        // The other one stands to the left.
        if (frame == 3 * SECOND) match.hold(Key::A);
        if (frame < 4 * SECOND) return;
        const glm::vec3 drawn = placeOn(match.client.scene(), platform, pusher);
        off   = std::max(off, glm::length(drawn - placeOn(match.server.scene(), platform, pusher)));
        apart = std::min(apart, drawn.x - placeOn(match.client.scene(), platform, other).x);
    }, &relay);
    std::printf("  drawn %.3f m off, %.3f m from the other\n", off, apart);
    CHECK(off < 0.1f);
    // Each is 0.6 m wide.
    CHECK(apart > 0.5f);
}

TEST("a shot from a moving platform is judged from where its shooter stood on it as it was drawn, at one on the floor, at one who rides too, in a jump, and from what floats") {
    const auto from = [](const glm::vec3& way, bool targetRides, bool jumps) {
        const glm::vec3 half{targetRides ? 4.0f : HALF.x, HALF.y, HALF.z};
        return worstAim(sailing(Aimer::platform, {box(half)}, way, 6.0f, 2.0f * HALF.y), jumps);
    };
    const float still = from(glm::vec3(0.0f), false, false);
    for (const bool rides : {false, true}) {
        for (const bool jumps : {false, true}) {
            const float worst = from({0.0f, 0.0f, 12.0f}, rides, jumps);
            std::printf("  rides %d, jumps %d: %.3f m, from one that stands %.3f m\n", rides, jumps, worst, still);
            CHECK(worst < 0.1f);
        }
    }
    const float raft = worstAim(afloat(Aimer::platform, {0.0f, 0.0f, 2.0f}), false);
    std::printf("  afloat: %.3f m\n", raft);
    CHECK(raft < 0.1f);
}

TEST("a character that leaves a moving platform and stays in the air is soon where the server has it") {
    EntityId platform;
    Match match(sailing(platform, {box(HALF)}, {0.0f, 0.0f, 12.0f}, 4.0f, 2.0f * HALF.y));
    const EntityId rider = match.walkers[0];
    addBehavior<Floater>(match.server.scene(), rider);
    addBehavior<Floater>(match.client.scene(), rider);
    Relay relay(match.port, {}, LAG_TURNS);
    match.play(9 * SECOND, [&](int frame) {
        if (frame == 5 * SECOND)     match.hold(Key::Space);
        if (frame == 5 * SECOND + 3) match.hold(Key::Space, false);
    }, &relay);
    // Steering brakes it in the air, so by now it only rises and sinks.
    const glm::vec3 there = positionOf(match.server.scene(), rider);
    const glm::vec3 here  = positionOf(match.client.scene(), match.client.scene().liveAt(rider.slot()));
    std::printf("  there %.3f %.3f %.3f, here %.3f %.3f %.3f\n", there.x, there.y, there.z, here.x, here.y, here.z);
    REQUIRE(match.server.scene().get<CharacterController>(rider).airborne);
    CHECK(glm::length(glm::vec2(here.x - there.x, here.z - there.z)) < 0.05f);
}
