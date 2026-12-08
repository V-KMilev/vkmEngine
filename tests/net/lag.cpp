// What the ends of a session do about the lag between them, at any tick rate.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "ecs/component/physics/character_controller.h"
#include "ecs/component/scene/transform.h"
#include "input/input_command.h"
#include "io/project/project.h"
#include "io/project/tick_rate.h"
#include "net/latency/command_buffer.h"
#include "net/latency/command_packet.h"
#include "net/latency/interpolation.h"
#include "net/latency/pacing.h"
#include "net/latency/timing.h"
#include "net/wire/quantize.h"

#include "harness/check.h"
#include "harness/lockstep.h"
#include "harness/match.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

const float ROUNDED = 0.5f * glm::root_three<float>() * Quantize::POSITION_STEP;  ///< How far from the server's own pose one that the wire carried can be.

struct Course {
    float worstShot = 0.0f;    ///< The furthest that a rewound player was from where its shooter saw it.
    float least     = 1.0e9f;  ///< The least that a shot was taken back, in seconds.
    float walked    = 0.0f;    ///< How far the server let the shooter walk.
    float apart     = 0.0f;    ///< How far the shooter's ends are from each other at the end, at rest.
    int   shots     = 0;
};

Course play(uint32_t rate) {
    const auto second = static_cast<int>(rate);
    const auto frames = [&](float seconds) { return static_cast<int>(std::lround(seconds * static_cast<float>(rate))); };
    Match match(1, rate, rate);
    Game& shooter = match.client;
    int  now = 0;
    // Each of the three ends pumps the relay twice a frame.
    Relay relay(
        match.port,
        [&](size_t, bool up, std::vector<uint8_t>&) { return !up || now < frames(4.5f) || now >= frames(4.7f); },
        3 * 2 * frames(0.25f)
    );
    REQUIRE(shooter.join(relay.address(), rate));
    REQUIRE(match.second.join(loopback(match.port), rate));

    Course course;
    float from = 0.0f;
    int lastMade = 0;
    std::vector<glm::vec3> seen(1, glm::vec3(0.0f));
    runLockstep({&match.server, &shooter, &match.second}, 7 * second, [&](int frame) {
        now = frame;
        Scene& world = match.server.scene();
        // The second player joins straight and the shooter through the relay, so either may be seated first.
        const EntityId driven = world.liveAt(match.clientNet().localEntity().slot());
        const EntityId target = driven == match.walkers[0] ? match.walkers[1] : match.walkers[0];
        if (frame == frames(2.5f)) match.hold(Key::W, true, &match.second);
        if (frame == 4 * second) {
            from = positionOf(world, driven).x;
            match.hold(Key::D);
        }
        if (frame == 5 * second) match.hold(Key::D, false);

        // Each command says which frame it was made in, and so what its player saw.
        seen.push_back(positionOf(shooter.scene(), shooter.scene().liveAt(target.slot())));
        const int next = frame + 1;
        uint8_t said[sizeof next];
        std::memcpy(said, &next, sizeof next);
        REQUIRE(shooter.engine().input().setPayload(said, sizeof said));

        if (frame == 7 * second) {
            const glm::vec3 there = positionOf(world, driven);
            course.walked = there.x - from;
            course.apart  = glm::length(there - positionOf(shooter.scene(), match.clientNet().localEntity()));
        }
        if (frame < 4 * second) return;
        const InputCommand& command = match.serverNet().commandFor(driven);
        int made = 0;
        REQUIRE(command.payloadSize == sizeof made);
        std::memcpy(&made, command.payload.data(), sizeof made);
        // A repeat stands in for a command not yet heard, with the last one's payload.
        if (made <= lastMade) return;
        lastMade = made;

        const glm::vec3 present = positionOf(world, target);
        const NetSession::Rewind back(match.serverNet(), world, driven);
        const glm::vec3 judged = positionOf(world, target);
        ++course.shots;
        course.worstShot = std::max(course.worstShot, glm::length(judged - seen[static_cast<size_t>(made)]));
        course.least     = std::min(course.least, (judged.z - present.z) / WALK_SPEED);
    }, &relay);
    return course;
}

InputCommand commandAt(uint32_t tick, uint32_t pressed = 0) {
    InputCommand command;
    command.tick    = tick;
    command.pressed = pressed;
    command.axis[0] = 1.0f;
    return command;
}

constexpr uint32_t RATE = 64;

NetCommandBuffer queueAt(uint32_t tickRate) {
    return NetCommandBuffer(queueMost(tickRate), historyTicks(tickRate, 1.0f));
}

} // namespace

TEST("half a second of lag and a burst of loss are made up for alike at the lowest, the usual and the highest tick rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, Config::DEFAULT_TICK_RATE, Config::MAX_TICK_RATE}) {
        const Course course = play(rate);
        REQUIRE(course.shots > 0);
        // A shot is judged where its shooter saw the target, to the wire's rounding and that of the tick's fraction.
        const float fraction = WALK_SPEED / static_cast<float>(rate * NET_DRAWN_FRACTION_MAX);
        CHECK(course.worstShot <= ROUNDED + fraction + 1e-4f);
        CHECK(course.least >= 0.5f);
        // Ends that differ by what the wire's rounding can make are not corrected, with every command kept in flight.
        const float flight = static_cast<float>(historyTicks(rate, Project{}.maxLag)) / static_cast<float>(rate);
        CHECK(course.apart <= glm::root_three<float>() * (Quantize::POSITION_STEP + 0.5f * Quantize::VELOCITY_STEP * flight));
        CHECK(course.walked > 0.75f * WALK_SPEED);
    }
    CHECK(countInLog("is no longer being corrected") == 0);
    CHECK(countInLog("ignoring it") == 0);
}

TEST("a lag longer than the project makes up for is said once, and the client plays on") {
    Match match;
    const float beyond = Project{}.maxLag + 0.5f;
    Relay relay(match.port, {}, static_cast<int>(2.0f * beyond * TICK_RATE));
    match.play(5 * TICK_RATE, [&](int frame) {
        if (frame < 5 * static_cast<int>(TICK_RATE)) return;
        CHECK(match.clientNet().isPlaying());
    }, &relay);
    CHECK(countInLog("is no longer being corrected") == 1);
}

TEST("a link that loses nothing makes a client run no tick again, walking, at a stick's partial push and through a jump") {
    Match match;
    glm::vec3 started(0.0f);
    match.play(600, [&](int frame) {
        if (frame == 1) started = positionOf(match.server.scene(), match.walkers[0]);
        if (frame == 60)  match.hold(Key::D);
        if (frame == 120) match.hold(Key::D, false);
        if (frame == 150) match.hold(Key::E);
        if (frame == 400) match.hold(Key::Space);
        if (frame == 401) match.hold(Key::Space, false);
        if (frame == 500) match.hold(Key::E, false);
    });
    REQUIRE(positionOf(match.server.scene(), match.walkers[0]).x > started.x + 5.0f);
    REQUIRE(Walker::serverPresses == 1);
    CHECK(Walker::replayed == 0);
}

TEST("a press whose tick ran on a repeat counts, though every packet with it is lost for longer than a round trip") {
    Match match;
    int now = 0;
    const int silent = static_cast<int>(queueMost(TICK_RATE)) + 10;
    Relay relay(match.port, [&](size_t, bool up, std::vector<uint8_t>&) { return !up || now < 100 || now >= 100 + silent; });
    match.play(200, [&](int frame) {
        now = frame;
        if (frame == 103) match.hold(Key::Space);
        if (frame == 104) match.hold(Key::Space, false);
    }, &relay);
    CHECK(Walker::serverPresses == 1);
}

TEST("a server that hitches for a quarter second skips none of a player's commands and repeats none, at any tick rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, RATE, Config::MAX_TICK_RATE}) {
        NetCommandBuffer queue = queueAt(rate);
        uint32_t made = 0, ran = 0;
        const auto arrive = [&](uint32_t count) {
            std::vector<InputCommand> commands;
            for (uint32_t i = 0; i < count; ++i) commands.push_back(commandAt(++made));
            queue.accept(commands);
        };
        arrive(1);
        const uint32_t hitch = rate / 4;
        for (int round = 0; round < 3; ++round) {
            // All that the players sent in the hitch waits for the first of the ticks that make up for it.
            arrive(hitch);
            for (uint32_t i = 0; i < hitch; ++i) {
                queue.next(++ran);
                CHECK(queue.newestRunTick() == ran);
            }
            CHECK(queue.settle() == 2);
        }
        CHECK(queue.skippedCommands() == 0);
        CHECK(queue.repeatedTicks() == 0);
    }
}

TEST("commands that stay waiting past the most that may are skipped, the oldest first, and the next one carries their edges") {
    NetCommandBuffer queue = queueAt(RATE);
    const uint32_t most = queueMost(RATE);
    std::vector<InputCommand> commands;
    for (uint32_t tick = 1; tick <= most + 5; ++tick) commands.push_back(commandAt(tick, 1u << (tick - 1)));
    queue.accept(commands);
    // A packet repeats the commands before its own.
    queue.accept(commands);
    CHECK(queue.next(1).pressed == 1u);

    CHECK(queue.settle() == most);
    CHECK(queue.skippedCommands() == 5);
    CHECK(queue.next(2).pressed == 0x7Eu);
    CHECK(queue.newestRunTick() == 7);
}

TEST("commands wait at the server NET_QUEUE_SECONDS longer than the next tick and a lost packet need, to within a tick, at any tick rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, RATE, Config::MAX_TICK_RATE}) {
        NetCommandBuffer queue = queueAt(rate);
        // A second of commands at once.
        std::vector<InputCommand> commands;
        for (uint32_t tick = 1; tick <= rate; ++tick) commands.push_back(commandAt(tick));
        queue.accept(commands);
        queue.next(1);
        const float longer = (static_cast<float>(queue.settle()) - queueLeast(rate)) / static_cast<float>(rate);
        CHECK(longer > NET_QUEUE_SECONDS);
        CHECK(longer <= NET_QUEUE_SECONDS + 1.0f / static_cast<float>(rate));
    }
}

TEST("a queue holds no more commands than a session keeps, however many a packet brings") {
    NetCommandBuffer queue = queueAt(RATE);
    const uint32_t kept = historyTicks(RATE, 1.0f);
    std::vector<InputCommand> commands;
    for (uint32_t tick = 1; tick <= kept; ++tick) commands.push_back(commandAt(tick));
    queue.accept(commands);
    CHECK(queue.skippedCommands() == 0);
    queue.accept({commandAt(kept + 1)});
    CHECK(queue.skippedCommands() == 1);
    CHECK(queue.heardTick() == kept + 1);
}

TEST("with no command waiting, a repeat moves the body for as many ticks as it claims of the client's, and an edge that comes later still counts") {
    NetCommandBuffer queue = queueAt(RATE);
    const uint32_t most = queueMost(RATE);
    CHECK(queue.next(1).axis[0] == 0.0f);
    CHECK(queue.repeatedTicks() == 0);

    queue.accept({commandAt(10, 1u)});
    CHECK(queue.next(2).pressed == 1u);
    uint32_t moved = 0;
    for (uint32_t tick = 3; tick < 3 + 2 * most; ++tick) {
        const InputCommand repeat = queue.next(tick);
        CHECK(repeat.pressed == 0u);
        CHECK(repeat.tick == tick);
        if (repeat.axis[0] != 0.0f) ++moved;
    }
    CHECK(moved == most);
    CHECK(queue.newestRunTick() == 10 + most);
    CHECK(queue.settle() == 0);

    // The first came too late to run.
    queue.accept({commandAt(11, 2u), commandAt(11 + most)});
    const InputCommand next = queue.next(100);
    CHECK(queue.newestRunTick() == 11 + most);
    CHECK(next.pressed == 2u);
    CHECK(next.axis[0] == 1.0f);
}

TEST("a client whose commands wait longer than its queue's target slows down, and one whose queue runs dry speeds up, at any tick rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, RATE, Config::MAX_TICK_RATE}) {
        NetPacing pacing;
        for (int i = 0; i < 200; ++i) pacing.report(queueMost(rate), 0.1f, rate);
        CHECK(pacing.scale() < 1.0f);
        CHECK_NEAR(pacing.target(), queueLeast(rate), 0.01f);
        for (int i = 0; i < 400; ++i) pacing.report(0, 0.1f, rate);
        CHECK(pacing.scale() > 1.0f);
        // Readings as far apart as they can be.
        for (int i = 0; i < 200; ++i) pacing.report(i % 2 ? queueMost(rate) : 0, 0.1f, rate);
        CHECK(pacing.target() < static_cast<float>(queueMost(rate)));
        CHECK(pacing.target() > queueLeast(rate));
        CHECK((1u << NET_QUEUE_DEPTH_BITS) > queueMost(rate));
    }
}

TEST("a player put elsewhere while it stands is drawn there at once, and one put right as far while it walks through a lag eases there") {
    // The furthest that the client's picture of its own character moves from one frame to the next.
    const auto furthest = [](bool walks) {
        Match match;
        Relay relay(match.port, {}, walks ? static_cast<int>(TICK_RATE) : 0);
        float most = 0.0f, last = 0.0f;
        match.play(5 * TICK_RATE, [&](int frame) {
            if (frame == 2 * static_cast<int>(TICK_RATE)) match.hold(Key::W, walks);
            if (frame == 3 * static_cast<int>(TICK_RATE)) {
                match.server.scene().get<Transform>(match.walkers[0]).position.z += 3.0f;
            }
            if (frame < 2 * static_cast<int>(TICK_RATE)) return;
            const float drawn = positionOf(match.client.scene(), match.clientNet().localEntity()).z;
            if (frame > 2 * static_cast<int>(TICK_RATE)) most = std::max(most, std::fabs(drawn - last));
            last = drawn;
        }, &relay);
        return most;
    };
    CHECK_NEAR(furthest(false), 3.0f, 2.0f * ROUNDED);
    CHECK(furthest(true) < 1.0f);
}

TEST("news one snapshot early runs the clock a client draws by a tenth faster for that snapshot's time, which is not seen, at any snapshot rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, 16u, Config::DEFAULT_TICK_RATE, 448u}) {
        // A frame is a snapshot's time, and each frame's snapshot names the next ticks.
        const float    interval = 1.0f / snapshotRate(rate);
        const uint32_t per      = static_cast<uint32_t>(static_cast<float>(rate) * interval);
        Scene scene;
        NetInterpolation clock(rate);
        uint32_t tick = 1000;
        for (int i = 0; i < 1024; ++i) {
            clock.heard(tick += per);
            clock.apply(scene, interval);
        }
        const double before = clock.renderTick();
        clock.heard(tick += 2 * per);
        clock.apply(scene, interval);
        const double faster = (clock.renderTick() - before) / per - 1.0;
        CHECK_NEAR(faster, 1.0 - std::exp(-static_cast<double>(NetInterpolation::MAX_DILATION)), 1e-4);
    }
}

TEST("the clock a client draws by closes the same share of any silence in the same time at any tick rate that sends as many snapshots, and never runs back") {
    const float frame = 1.0f / 64.0f;
    std::vector<double> left;
    for (const uint32_t rate : {64u, 128u, 448u}) {
        const uint32_t perFrame = rate / 64;
        for (const uint32_t silence : {16u, 128u}) {  // In frames.
            Scene scene;
            NetInterpolation clock(rate);
            uint32_t tick = 1000;
            double before = 0.0;
            const auto run = [&](bool heard) {
                tick += perFrame;
                if (heard) clock.heard(tick);
                clock.apply(scene, frame);
                CHECK(clock.renderTick() >= before);
                CHECK(clock.renderTick() <= tick);
                before = clock.renderTick();
            };
            clock.heard(tick);
            for (int i = 0; i < 256; ++i) run(true);
            // A frame after the snapshot arrived, it is drawn at the delay behind the server's clock.
            const double delay = clock.delayTicks() - perFrame;
            CHECK_NEAR(clock.behindTicks(), static_cast<float>(delay), 1e-3f);

            for (uint32_t i = 0; i < silence; ++i) run(false);
            const double owed = silence * perFrame - delay;
            // The first snapshot after it, and those of the next half second.
            for (int i = 0; i < 32; ++i) run(true);
            left.push_back((clock.behindTicks() - delay) / owed);
        }
    }
    for (const double share : left) {
        CHECK(share > 0.0);
        CHECK(share < 0.5);
        CHECK_NEAR(share, left.front(), 0.02);
    }
}

TEST("the clock a client draws by stands still, and never runs back, when a server that stalled goes on and the delay grows at once, at any snapshot rate") {
    for (const uint32_t rate : {Config::MIN_TICK_RATE, 16u, Config::DEFAULT_TICK_RATE, 448u}) {
        const float    interval = 1.0f / snapshotRate(rate);
        const uint32_t per      = static_cast<uint32_t>(static_cast<float>(rate) * interval);
        Scene scene;
        NetInterpolation clock(rate);
        uint32_t tick   = 1000;
        double   before = 0.0;
        const auto frame = [&] {
            clock.apply(scene, interval);
            CHECK(clock.renderTick() >= before);
            CHECK(clock.renderTick() <= tick);
            before = clock.renderTick();
        };
        for (int i = 0; i < 256; ++i) {
            clock.heard(tick += per);
            frame();
        }
        // The server stalls for 128 snapshots' time, then sends the next tick.
        for (int i = 0; i < 128; ++i) frame();
        clock.heard(tick += per);
        // Where it eases to is now so far behind it that easing would run it back.
        REQUIRE(clock.delayTicks() - clock.behindTicks() > static_cast<float>(per) / NetInterpolation::MAX_DILATION);
        frame();
        for (int i = 0; i < 128; ++i) {
            clock.heard(tick += per);
            frame();
        }
    }
}
