// What a client predicts besides movement, the jumps a server makes, a predicted tick's clock, a client's play time, and hosting from the game.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "base/math/damp.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/transform.h"
#include "io/project/project.h"
#include "io/scene/prefab.h"
#include "net/latency/sample_track.h"
#include "net/net_session.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"
#include "system/physics/teleport.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/projects.h"
#include "harness/world.h"

namespace PredictedPlay {

using namespace Vkm::Engine;

struct Clip {
    uint32_t rounds = 0;
};

struct Gate {
    bool open = false;
};

// The world's clock, as a behavior reads it.
struct Moment {
    double   time = -1.0;
    uint64_t tick = 0;
};

constexpr double OPENS_AT = 3.0;  ///< The world's time at which every Gate opens, in seconds.

// One round a press of Jump.
class Trigger : public Behavior<Trigger> {
    public:
        void onFixedUpdate(float) override {
            Clip* clip = tryGet<Clip>();
            if (isSimulated() && clip && clip->rounds > 0 && pressed("Jump")) --clip->rounds;
        }
};

class Opener : public Behavior<Opener> {
    public:
        void onFixedUpdate(float) override {
            Gate* gate = tryGet<Gate>();
            if (isSimulated() && gate) gate->open = worldTime() >= OPENS_AT;
        }
};

// A press of Jump gives its entity a Gate, or takes the one it has.
class Giver : public Behavior<Giver> {
    public:
        void onFixedUpdate(float) override {
            if (!isSimulated() || !pressed("Jump") || !(granted || isMine())) return;
            if (tryGet<Gate>()) scene().remove<Gate>(entity());
            else                getOrAdd<Gate>();
        }

        static inline bool granted = true;  ///< Whether the server does it too.
};

// The world's clock at a press of Jump, at the server and at the pressing player's own end.
class Stamp : public Behavior<Stamp> {
    public:
        void onFixedUpdate(float) override {
            if (!isSimulated() || !pressed("Jump")) return;
            if (!isMine())           ran       = {worldTime(), worldTick()};
            else if (!isReplaying()) predicted = {worldTime(), worldTick()};
        }

        static inline Moment ran;
        static inline Moment predicted;
};

// The play time, as a behavior reads it.
class PlayWatch : public Behavior<PlayWatch> {
    public:
        void onUpdate(float) override { read.push_back(playTime()); }

        static inline std::vector<double> read;  ///< One entry a frame, in order.
};

// Turns its body to its player's look, as a first-person game does.
class Looker : public Behavior<Looker> {
    public:
        void onFixedUpdate(float) override {
            if (isSimulated()) get<Transform>().rotation = command().view;
        }
};

} // namespace PredictedPlay

VKM_REFLECT_BEGIN(::PredictedPlay::Clip)
    VKM_F(rounds)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::PredictedPlay::Gate)
    VKM_F(open)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::Trigger)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::Opener)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::Giver)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::Stamp)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::PlayWatch)
VKM_REFLECT_END()

VKM_BEHAVIOR(::PredictedPlay::Looker)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
using namespace PredictedPlay;
namespace Physics = Vkm::Physics;

namespace {

constexpr int LAG_FRAMES = 10;  ///< Each way, through a relay.

constexpr int LAG_TURNS = 2 * 2 * LAG_FRAMES;  ///< Each of the two ends pumps the relay twice a frame.

constexpr uint32_t FULL   = 20;
constexpr uint32_t REFILL = 30;

constexpr float JUMP = 3.0f;  ///< How far the server puts a body, in meters.

const float ROUNDED = 0.5f * glm::root_three<float>() * Quantize::POSITION_STEP;  ///< How far from the server's own pose one that the wire carried can be.

constexpr int SECOND = static_cast<int>(TICK_RATE);

// Every end's first character gets @p held and a behavior of type T, as a prefab gives them.
template <typename T, typename Component>
void give(Match& match, const Component& held) {
    for (Game* game : {&match.server, &match.client}) {
        game->scene().add(match.walkers[0], held);
        addBehavior<T>(game->scene(), match.walkers[0]);
    }
}

float yawOf(const glm::quat& rotation) {
    float yaw   = 0.0f;
    float pitch = 0.0f;
    Math::toYawPitch(Math::computeForward(rotation), yaw, pitch);
    return yaw;
}

// A player's view, which follows nothing yet.
uint32_t addFollowingEye(Scene& scene) {
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    scene.add(eye, Camera{});
    scene.add(eye, FollowCamera{});
    return eye.slot();
}

template <typename Component>
const Component& clientCopy(Match& match) {
    Scene& client = match.client.scene();
    return client.get<Component>(client.liveAt(match.walkers[0].slot()));
}

} // namespace

TEST("a predicted component of a player's own character changes at the press, stays against the snapshots before it, and takes a refill with the presses since run again") {
    NetSchema::replicate<Clip>(NetSchema::Predicted);
    Match match;
    give<Trigger>(match, Clip{FULL});
    Relay relay(match.port, {}, LAG_TURNS);
    const int firstPress = 2 * SECOND;
    const int refill     = 4 * SECOND;
    std::vector<uint32_t> afterFirst, afterSecond;
    match.play(6 * SECOND, [&](int frame) {
        // A key held in one frame is pressed in the next.
        if (frame == firstPress - 1 || frame == refill) match.hold(Key::Space);
        if (frame == firstPress || frame == refill + 1) match.hold(Key::Space, false);
        // The press that follows is still on its way when the refill reaches the client.
        if (frame == refill) match.server.scene().get<Clip>(match.walkers[0]).rounds = REFILL;
        if (frame < firstPress) return;
        const uint32_t rounds = clientCopy<Clip>(match).rounds;
        if (frame <= refill) afterFirst.push_back(rounds);
        else                 afterSecond.push_back(rounds);
    }, &relay);

    REQUIRE(!afterFirst.empty());
    REQUIRE(!afterSecond.empty());
    for (const uint32_t rounds : afterFirst) CHECK(rounds == FULL - 1);
    CHECK(afterSecond.front() == FULL - 2);
    for (const uint32_t rounds : afterSecond) CHECK(rounds != REFILL);
    CHECK(afterSecond.back() == REFILL - 1);
    CHECK(match.server.scene().get<Clip>(match.walkers[0]).rounds == REFILL - 1);
}

TEST("a predicted component that the world's clock sets changes on the same tick at the server and the player's own end, so the client runs no tick again") {
    NetSchema::replicate<Gate>(NetSchema::Predicted);
    Match match;
    give<Opener>(match, Gate{});
    bool openBefore = true;
    match.play(5 * SECOND, [&](int frame) {
        // The first answers after the join find ticks that the client ran before it drove its character.
        if (frame == SECOND) Walker::replayed = 0;
        if (frame == 2 * SECOND) openBefore = clientCopy<Gate>(match).open;
    });

    CHECK(!openBefore);
    CHECK(clientCopy<Gate>(match).open);
    CHECK(match.server.scene().get<Gate>(match.walkers[0]).open);
    CHECK(Walker::replayed == 0);
}

TEST("a predicted component that a player's own end adds or removes is so from the press on, and is as the server has it where the server did neither") {
    NetSchema::replicate<Gate>(NetSchema::Predicted);
    const int press = 2 * SECOND;
    for (const bool had : {false, true}) {
        for (const bool granted : {true, false}) {
            Giver::granted = granted;
            Match match;
            for (Game* game : {&match.server, &match.client}) {
                if (had) game->scene().add(match.walkers[0], Gate{});
                addBehavior<Giver>(game->scene(), match.walkers[0]);
            }
            Relay relay(match.port, {}, LAG_TURNS);
            std::vector<bool> has;
            match.play(4 * SECOND, [&](int frame) {
                if (frame == press - 1) Walker::replayed = 0;
                if (frame == press - 1) match.hold(Key::Space);
                if (frame == press) match.hold(Key::Space, false);
                if (frame < press) return;
                Scene& client = match.client.scene();
                has.push_back(client.has<Gate>(client.liveAt(match.walkers[0].slot())));
            }, &relay);

            REQUIRE(!has.empty());
            CHECK(has.front() == !had);
            CHECK(has.back() == (granted ? !had : had));
            CHECK(match.server.scene().has<Gate>(match.walkers[0]) == has.back());
            if (!granted) continue;
            CHECK(std::count(has.begin(), has.end(), had) == 0);
            CHECK(Walker::replayed == 0);
        }
    }
}

TEST("worldTime and worldTick in a client's predicted tick are those of the tick in which the server runs its command, through a lag too") {
    Match match;
    for (Game* game : {&match.server, &match.client}) addBehavior<Stamp>(game->scene(), match.walkers[0]);
    Relay relay(match.port, {}, LAG_TURNS);
    match.play(4 * SECOND, [&](int frame) {
        if (frame == 2 * SECOND) match.hold(Key::Space);
        if (frame == 2 * SECOND + 1) match.hold(Key::Space, false);
    }, &relay);

    REQUIRE(Stamp::ran.time > 0.0);
    CHECK(Stamp::predicted.time == Stamp::ran.time);
    CHECK(Stamp::predicted.tick == Stamp::ran.tick);
}

TEST("a client's play time goes on evenly as it joins a server that has run longer or shorter than it, and as it leaves") {
    for (const bool longer : {true, false}) {
        Match match;
        const Clock& own = match.client.clock();
        addBehavior<PlayWatch>(match.client.scene(), match.walkers[0]);
        (longer ? match.server : match.client).clock().requestStep(5 * SECOND);
        match.play(3 * SECOND, [&](int frame) {
            if (frame == SECOND) {
                PlayWatch::read.clear();
                REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
            }
            if (frame != 2 * SECOND) return;
            REQUIRE(match.clientNet().isPlaying());
            // The two clocks are far apart, so a leap would show.
            REQUIRE(std::fabs(worldTime(match.clientNet(), own) - own.simTime()) > 4.0);
            match.clientNet().close();
        }, nullptr, false);

        const std::vector<double>& read = PlayWatch::read;
        REQUIRE(read.size() >= static_cast<size_t>(2 * SECOND));
        for (size_t i = 1; i < read.size(); ++i) CHECK_NEAR(read[i] - read[i - 1], own.fixedStep(), 1e-9);
    }
}

TEST("a player the server puts elsewhere with markTeleport while it walks through a lag is drawn there at once at its own end") {
    Match match;
    Relay relay(match.port, {}, LAG_TURNS);
    const int walks = 2 * SECOND;
    float most = 0.0f, last = 0.0f;
    match.play(4 * SECOND, [&](int frame) {
        if (frame == walks) match.hold(Key::W);
        if (frame == 3 * SECOND) {
            Scene& server = match.server.scene();
            server.get<Transform>(match.walkers[0]).position.z += JUMP;
            Rigidbody::markTeleport(bodyOf(server, match.walkers[0]));
        }
        if (frame < walks) return;
        const float drawn = positionOf(match.client.scene(), match.clientNet().localEntity()).z;
        if (frame > walks) most = std::max(most, std::fabs(drawn - last));
        last = drawn;
    }, &relay);

    // The whole jump in one frame, less the step walked back in it.
    CHECK(most > JUMP - WALK_SPEED / TICK_RATE - 2.0f * ROUNDED);
}

TEST("a player the server teleports looks the way it was put to face from then on, at every end, though the game turns its body to the look in every tick") {
    uint32_t eyeSlot = 0;
    Match match([&eyeSlot](Scene& scene) {
        scene.forEach<CharacterController>([&](EntityId id, CharacterController&) {
            addBehavior<Looker>(scene, id);
        });
        eyeSlot = addFollowingEye(scene);
    });
    Relay relay(match.port, {}, LAG_TURNS);
    const float yaw = 2.0f;
    std::vector<float> seen;
    float glided = 0.0f;
    match.play(5 * SECOND, [&](int frame) {
        Scene& client = match.client.scene();
        const EntityId eye = client.liveAt(eyeSlot);
        client.get<FollowCamera>(eye).target = match.clientNet().localEntity();
        if (frame == 3 * SECOND) {
            Transform to;
            to.position = {JUMP, 0.9f, JUMP};
            to.rotation = Math::fromYawPitch(yaw, 0.0f);
            teleport(match.server.scene(), match.walkers[0], to);
        }
        if (frame < 3 * SECOND) return;
        seen.push_back(yawOf(client.get<Transform>(eye).rotation));
        glided = std::max(glided, glm::length(client.get<CharacterController>(match.clientNet().localEntity()).glide.left.gap));
    }, &relay);

    // Turned in one frame, and never back.
    int turns = 0;
    for (size_t i = 1; i < seen.size(); ++i) turns += seen[i] != seen[i - 1] ? 1 : 0;
    CHECK(turns == 1);
    CHECK_NEAR(seen.front(), 0.0f, 1e-6f);
    CHECK_NEAR(seen.back(), yaw, 1e-3f);
    CHECK_NEAR(yawOf(match.server.scene().get<Transform>(match.walkers[0]).rotation), yaw, 1e-3f);
    // The view goes with it, and does not glide there.
    CHECK_NEAR(glided, 0.0f, 1e-3f);
}

TEST("a player the server spawns looks the way it was put to face from its first picture on, though the server has turned its body to its old look by then") {
    openProject();
    {
        World author;
        const EntityId walker = addWalker(author.scene, glm::vec3(0.0f));
        addBehavior<Looker>(author.scene, walker);
        REQUIRE(Prefab::save(author.scene, walker, "prefabs/player.json", author.resources));
    }
    uint32_t eyeSlot = 0;
    Match match([&eyeSlot](Scene& scene) { eyeSlot = addFollowingEye(scene); });
    NetSession& net = match.serverNet();
    const float yaw = 2.0f;
    EntityId spawned;
    net.onSpawn(
        [&](Scene& scene, ResourceManager& resources, PlayerId) {
            Transform at;
            at.position = {0.0f, 0.9f, 4.0f};
            at.rotation = Math::fromYawPitch(yaw, 0.0f);
            spawned     = net.instantiateShared(scene, resources, "prefabs/player.json", at);
            return spawned;
        },
        [](Scene&, ResourceManager&, PlayerId, EntityId) {}
    );
    Relay relay(match.port, {}, LAG_TURNS);
    std::vector<float> seen;
    float turnedTo = yaw;
    float faced    = 0.0f;
    match.play(3 * SECOND, [&](int) {
        Scene& client = match.client.scene();
        const EntityId mine = match.clientNet().localEntity();
        if (!client.has<Rigidbody>(mine)) return;
        const EntityId eye = client.liveAt(eyeSlot);
        faced = yawOf(match.server.scene().get<Transform>(spawned).rotation);
        // The game points its camera at the body once it has one.
        EntityId& target = client.get<FollowCamera>(eye).target;
        if (target) seen.push_back(yawOf(client.get<Transform>(eye).rotation));
        else        turnedTo = faced;
        target = mine;
    }, &relay);

    CHECK_NEAR(turnedTo, 0.0f, 1e-3f);
    REQUIRE(!seen.empty());
    for (const float each : seen) CHECK_NEAR(each, yaw, 1e-3f);
    // The server turns the body to the new look as it comes.
    CHECK_NEAR(faced, yaw, 1e-3f);
}

TEST("a glide of a player's view that is under way ends as the server teleports the player") {
    // Long enough to be under way as the answer comes.
    Match match([](Scene& scene) {
        scene.forEach<CharacterController>([](EntityId, CharacterController& cc) { cc.stepClimbTime = 2.0f; });
    });
    Relay relay(match.port, {}, LAG_TURNS);
    int   arrived = 0;  // The frames in which this end had the player at the new place.
    float before  = 0.0f;
    float after   = 0.0f;
    match.play(4 * SECOND, [&](int frame) {
        if (frame < 3 * SECOND) return;
        Scene& client = match.client.scene();
        const EntityId player = match.clientNet().localEntity();
        CharacterController& walk = client.get<CharacterController>(player);
        if (frame == 3 * SECOND) {
            walk.glide.left.gap = {0.0f, 0.3f, 0.0f};
            Transform to;
            to.position = {JUMP, 0.9f, JUMP};
            teleport(match.server.scene(), match.walkers[0], to);
        }
        const bool there = client.get<Transform>(player).position.x > 0.0f;
        arrived += there ? 1 : 0;
        float& most = there ? after : before;
        most = std::max(most, glm::length(walk.glide.left.gap));
    }, &relay);

    CHECK(before > 0.25f);
    CHECK(arrived > 0);
    CHECK_NEAR(after, 0.0f, 1e-3f);
}

TEST("the glide of a player's view settles on evenly while the server's answers move the player and its ticks run again") {
    // A glide long enough to be under way as each answer comes.
    Match match([](Scene& scene) {
        scene.forEach<CharacterController>([](EntityId, CharacterController& cc) { cc.stepClimbTime = 2.0f; });
    });
    Relay relay(match.port, {}, LAG_TURNS);
    const int glides = 3 * SECOND;
    Math::Settling<glm::vec3> due;
    float uneven = 0.0f;
    match.play(5 * SECOND, [&](int frame) {
        if (frame < glides) return;
        CharacterController& mine = match.client.scene().get<CharacterController>(match.clientNet().localEntity());
        if (frame == glides) {
            Walker::replayed    = 0;
            mine.glide.left.gap = {0.0f, 0.3f, 0.0f};
        }
        if (frame % 7 == 0) match.server.scene().get<Transform>(match.walkers[0]).position.x += 0.1f;
        if (frame > glides) uneven = std::max(uneven, glm::distance(mine.glide.left.gap, due.gap));
        due = mine.glideAfter(match.client.clock().fixedStep());
    }, &relay);

    CHECK(Walker::replayed > 0);
    CHECK(uneven < 1e-3f);
}

TEST("a body the server puts elsewhere with markTeleport is drawn there at once by a client that does not own it, also when every other snapshot is lost") {
    Match match;
    // The snapshots that this end hears name every second tick.
    Relay relay(match.port, [](size_t index, bool up, std::vector<uint8_t>&) {
        return up || index < 60 || index % 2 == 0;
    });
    const float speed = 3.0f;
    std::vector<float> drawn;
    match.play(150, [&](int frame) {
        Scene& server = match.server.scene();
        const EntityId crate = match.crates[2];
        if (frame == 30) bodyOf(server, crate).motion = Physics::Motion::Kinematic;
        if (frame > 30) server.get<Transform>(crate).position.x += speed / TICK_RATE;
        if (frame == 90) {
            server.get<Transform>(crate).position.x += JUMP;
            Rigidbody::markTeleport(bodyOf(server, crate));
        }
        Scene& client = match.client.scene();
        if (frame > 70) drawn.push_back(positionOf(client, client.liveAt(crate.slot())).x);
    }, &relay);

    // Two samples apart, past what the crate moves between them.
    const float walked = 2.0f * speed / TICK_RATE + Quantize::POSITION_STEP;
    int cuts = 0;
    float most = 0.0f;
    for (size_t i = 1; i < drawn.size(); ++i) {
        const float step = drawn[i] - drawn[i - 1];
        if (step > walked) ++cuts;
        most = std::max(most, step);
    }
    CHECK(cuts == 1);
    CHECK(most > JUMP);
}

TEST("a track draws two samples with a jump between them as a cut at the second, and blends two without one") {
    SampleTrack track;
    const glm::quat still(1.0f, 0.0f, 0.0f, 0.0f);
    track.record(10, glm::vec3(0.0f), still, 0);
    track.record(12, glm::vec3(2.0f, 0.0f, 0.0f), still, 0);
    track.record(14, glm::vec3(2.0f + JUMP, 0.0f, 0.0f), still, 1);
    glm::vec3 at(0.0f);
    glm::quat turned = still;

    REQUIRE(track.poseAt(11.0, at, turned));
    CHECK_NEAR(at.x, 1.0f, 1e-6f);
    REQUIRE(track.poseAt(13.5, at, turned));
    CHECK(at.x == 2.0f);
    REQUIRE(track.poseAt(14.0, at, turned));
    CHECK(at.x == 2.0f + JUMP);
}

TEST("hosting from the game is refused on a server, which goes on serving, and in a project whose port is 0") {
    Game game;
    NetSession& net = game.engine().net();
    REQUIRE(game.serve(0, 1, TICK_RATE));
    CHECK(!net.host());
    CHECK(net.role() == NetRole::Server);

    Project portless;
    portless.netPort = 0;
    game.giveGame(portless);
    CHECK(!net.host());
    CHECK(net.ending() == NetEnd::NoPort);
}
