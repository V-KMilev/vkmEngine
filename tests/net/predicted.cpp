// What a client predicts besides movement, the jumps a server makes, a predicted tick's clock, a client's play time, and hosting from the game.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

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
#include "net/latency/timing.h"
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

TEST("a component that a game predicts changes at the press, and is as the server has it where the two differ") {
    NetSchema::replicate<Clip>(NetSchema::Predicted);
    NetSchema::replicate<Gate>(NetSchema::Predicted);
    const int firstPress = 2 * SECOND;
    const int refill     = 4 * SECOND;
    for (const bool had : {false, true}) {
        for (const bool granted : {true, false}) {
            std::printf("  had a gate: %d, granted: %d\n", had, granted);
            Giver::granted = granted;
            Match match;
            give<Trigger>(match, Clip{FULL});
            for (Game* game : {&match.server, &match.client}) {
                if (had) game->scene().add(match.walkers[0], Gate{});
                addBehavior<Giver>(game->scene(), match.walkers[0]);
            }
            Relay relay(match.port, {}, LAG_TURNS);
            std::vector<bool> has;
            std::vector<uint32_t> afterFirst, afterSecond;
            match.play(6 * SECOND, [&](int frame) {
                if (frame == firstPress - 1) Walker::replayed = 0;
                // A key held in one frame is pressed in the next.
                if (frame == firstPress - 1 || frame == refill) match.hold(Key::Space);
                if (frame == firstPress || frame == refill + 1) match.hold(Key::Space, false);
                if (frame == refill) {
                    Scene& server = match.server.scene();
                    CHECK(server.has<Gate>(match.walkers[0]) == (granted ? !had : had));
                    if (granted) CHECK(Walker::replayed == 0);
                    // The press that follows is still on its way when the refill reaches the client.
                    server.get<Clip>(match.walkers[0]).rounds = REFILL;
                }
                if (frame < firstPress) return;
                const uint32_t rounds = clientCopy<Clip>(match).rounds;
                if (frame > refill) {
                    afterSecond.push_back(rounds);
                    return;
                }
                afterFirst.push_back(rounds);
                Scene& client = match.client.scene();
                has.push_back(client.has<Gate>(client.liveAt(match.walkers[0].slot())));
            }, &relay);

            REQUIRE(!afterSecond.empty());
            CHECK(has.front() == !had);
            CHECK(has.back() == (granted ? !had : had));
            if (granted) CHECK(std::count(has.begin(), has.end(), had) == 0);
            for (const uint32_t rounds : afterFirst) CHECK(rounds == FULL - 1);
            CHECK(afterSecond.front() == FULL - 2);
            for (const uint32_t rounds : afterSecond) CHECK(rounds != REFILL);
            CHECK(afterSecond.back() == REFILL - 1);
            CHECK(match.server.scene().get<Clip>(match.walkers[0]).rounds == REFILL - 1);
        }
    }
}

TEST("the world's clock reads the same at the server and at a player's own end in the tick of a command") {
    NetSchema::replicate<Gate>(NetSchema::Predicted);
    for (const bool lagged : {false, true}) {
        std::printf("  lagged: %d\n", lagged);
        Stamp::ran       = {};
        Stamp::predicted = {};
        Match match;
        give<Opener>(match, Gate{});
        for (Game* game : {&match.server, &match.client}) addBehavior<Stamp>(game->scene(), match.walkers[0]);
        // The client's own clock is half a second ahead.
        match.client.clock().requestStep(SECOND / 2);
        Relay relay(match.port, {}, LAG_TURNS);
        bool openBefore = true;
        double behind   = 0.0;
        match.play(4 * SECOND, [&](int frame) {
            if (frame == 2 * SECOND) {
                match.hold(Key::Space);
                openBefore = clientCopy<Gate>(match).open;
                // The first answers after the join find ticks that the client ran before it drove its character.
                Walker::replayed = 0;
            }
            if (frame == 2 * SECOND + 1) match.hold(Key::Space, false);
            if (frame < 4 * SECOND) return;
            behind = worldTime(match.serverNet(), match.server.clock()) - worldTime(match.clientNet(), match.client.clock());
        }, lagged ? &relay : nullptr);

        REQUIRE(Stamp::ran.time > 0.0);
        CHECK(Stamp::predicted.time == Stamp::ran.time);
        CHECK(Stamp::predicted.tick == Stamp::ran.tick);
        // What the clock sets changes at both ends in the same tick, so the client runs none again.
        CHECK(!openBefore);
        CHECK(clientCopy<Gate>(match).open);
        CHECK(match.server.scene().get<Gate>(match.walkers[0]).open);
        CHECK(Walker::replayed == 0);
        // Outside a tick, a client reads the time of the world that it draws.
        CHECK(behind > 0.0);
        if (!lagged) CHECK(behind <= NET_SNAPSHOTS_BEHIND / TICK_RATE);
    }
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

TEST("a player whom the server teleports while it walks is there at once, and looks the way it was put to face") {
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
    float glided = 0.0f, most = 0.0f, last = 0.0f;
    match.play(5 * SECOND, [&](int frame) {
        Scene& client = match.client.scene();
        const EntityId eye  = client.liveAt(eyeSlot);
        const EntityId mine = match.clientNet().localEntity();
        client.get<FollowCamera>(eye).target = mine;
        if (frame == 2 * SECOND) match.hold(Key::W);
        if (frame == 3 * SECOND) {
            Transform to = match.server.scene().get<Transform>(match.walkers[0]);
            to.position.z += JUMP;
            to.rotation = Math::fromYawPitch(yaw, 0.0f);
            teleport(match.server.scene(), match.walkers[0], to);
        }
        if (frame < 3 * SECOND) return;
        const float drawn = positionOf(client, mine).z;
        if (frame > 3 * SECOND) most = std::max(most, std::fabs(drawn - last));
        last = drawn;
        seen.push_back(yawOf(client.get<Transform>(eye).rotation));
        glided = std::max(glided, glm::length(client.get<CharacterController>(mine).glide.left.gap));
    }, &relay);

    // The whole jump in one frame, less the step walked back in it.
    CHECK(most > JUMP - WALK_SPEED / TICK_RATE - 2.0f * ROUNDED);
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

TEST("a player that the game spawns looks the way it was put to face from its first picture on") {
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
    const auto spawnBy = [yaw](NetSession& by, Scene& scene, ResourceManager& resources) {
        Transform at;
        at.position = {0.0f, 0.9f, 4.0f};
        at.rotation = Math::fromYawPitch(yaw, 0.0f);
        return by.instantiateShared(scene, resources, "prefabs/player.json", at);
    };
    EntityId spawned;
    net.onSpawn([&](Scene& scene, ResourceManager& resources, PlayerId) { return spawned = spawnBy(net, scene, resources); });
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

    // The server had turned the body to its player's old look before the client had it.
    CHECK_NEAR(turnedTo, 0.0f, 1e-3f);
    REQUIRE(!seen.empty());
    for (const float each : seen) CHECK_NEAR(each, yaw, 1e-3f);
    // The server turns the body to the new look as it comes.
    CHECK_NEAR(faced, yaw, 1e-3f);

    Game alone;
    Scene& scene = alone.scene();
    addFloor(scene);
    const EntityId eye = scene.liveAt(addFollowingEye(scene));
    NetSession& own    = alone.engine().net();
    own.onSpawn([&](Scene& world, ResourceManager& resources, PlayerId) { return spawnBy(own, world, resources); });
    alone.run(3, [&](int) { scene.get<FollowCamera>(eye).target = own.localEntity(); });
    CHECK_NEAR(yawOf(scene.get<Transform>(eye).rotation), yaw, 1e-5f);
}

TEST("a body, and a thing that is none, is drawn at once where the server teleports it, by a client that does not own it, also when every other snapshot is lost") {
    EntityId lamp;
    Match match([&](Scene& scene) {
        lamp = scene.createEntity();
        scene.add(lamp, Transform{}).position = {0.0f, 1.0f, 9.0f};
    });
    // The snapshots that this end hears name every second tick.
    Relay relay(match.port, [](size_t index, bool up, std::vector<uint8_t>&) {
        return up || index < 60 || index % 2 == 0;
    });
    const float speed = 3.0f;
    const EntityId moved[] = {match.crates[2], lamp};
    std::vector<float> drawn[2];
    match.play(150, [&](int frame) {
        Scene& server = match.server.scene();
        Scene& client = match.client.scene();
        if (frame == 30) bodyOf(server, moved[0]).motion = Physics::Motion::Kinematic;
        for (size_t i = 0; i < 2; ++i) {
            Transform& at = server.get<Transform>(moved[i]);
            if (frame > 30) at.position.x += speed / TICK_RATE;
            if (frame == 90) {
                Transform to = at;
                to.position.x += JUMP;
                teleport(server, moved[i], to);
            }
            if (frame > 70) drawn[i].push_back(positionOf(client, client.liveAt(moved[i].slot())).x);
        }
    }, &relay);

    // Two samples apart, past what they move between them.
    const float walked = 2.0f * speed / TICK_RATE + Quantize::POSITION_STEP;
    for (const std::vector<float>& path : drawn) {
        int cuts = 0;
        float most = 0.0f;
        for (size_t i = 1; i < path.size(); ++i) {
            const float step = path[i] - path[i - 1];
            if (step > walked) ++cuts;
            most = std::max(most, step);
        }
        CHECK(cuts == 1);
        CHECK(most > JUMP);
    }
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
