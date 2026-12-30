// The frame clock: how many ticks a frame runs, and how long a frame lasts, as the world sees them. A test that sleeps checks what holds however long the sleep took.

#include <algorithm>
#include <chrono>
#include <thread>

#include "core/clock.h"
#include "system/script/game_handles.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int frameTicks(Clock& clock) {
    clock.beginFrame();
    int ticks = 0;
    while (clock.consumeFixedStep()) ++ticks;
    return ticks;
}

} // namespace

TEST("a paused world runs no tick, a stepped one runs exactly its steps in a frame as long as they are, and a held one waits") {
    Clock clock;
    clock.setTickRate(60);
    frameTicks(clock);
    clock.setPaused(true);

    sleepMs(50);
    CHECK(frameTicks(clock) == 0);
    CHECK(clock.isSimulationStill());
    CHECK(clock.deltaTime() > 0.0f);

    clock.requestStep(3);
    sleepMs(50);
    CHECK(frameTicks(clock) == 3);
    CHECK(clock.tick() == 3u);
    CHECK(clock.deltaTime() == 3.0f * clock.fixedStep());
    CHECK(clock.simDelta() == 3.0f * clock.fixedStep());

    // A waiting world takes no step, a queued one included, until its wait ends. Each frame lasts its own steps all the same.
    clock.setWorldWaiting(true);
    for (int frame = 0; frame < 2; ++frame) {
        clock.requestStep(2);
        CHECK(frameTicks(clock) == 0);
        CHECK(clock.deltaTime() == 2.0f * clock.fixedStep());
    }
    clock.setWorldWaiting(false);
    CHECK(frameTicks(clock) == 4);
    CHECK(clock.tick() == 7u);
}

TEST("a frame the world waits in after a tick lasts the tick it ran, and the frame that ends the wait the step left") {
    Clock clock;
    clock.setTickRate(50);
    clock.setPaused(true);
    frameTicks(clock);

    // As Engine::run does: a tick makes what the world must wait for, and the wait starts after it.
    clock.requestStep(2);
    clock.beginFrame();
    CHECK(clock.consumeFixedStep());
    clock.setWorldWaiting(true);
    CHECK(!clock.consumeFixedStep());
    CHECK_NEAR(clock.simDelta(), clock.fixedStep(), 1e-6f);
    CHECK(!clock.isSimulationStill());

    clock.beginFrame();
    clock.setWorldWaiting(false);
    CHECK(clock.consumeFixedStep());
    CHECK(!clock.consumeFixedStep());
    CHECK_NEAR(clock.simDelta(), clock.fixedStep(), 1e-6f);
}

TEST("the ticks and the time simulated keep pace with time at the tick rate, whatever the frame rate") {
    Clock clock;
    clock.setTickRate(30);
    CHECK(clock.fixedStep() == 1.0f / 30.0f);

    // Frames of uneven length: the ticks taken and the fraction left add up to the time that passed.
    const double step = clock.fixedStep();
    frameTicks(clock);
    const int lengths[] = {3, 41, 7, 23, 2, 60, 11, 17, 5, 33};
    double passed = 0.0;
    for (const int ms : lengths) {
        sleepMs(ms);
        clock.beginFrame();
        while (clock.consumeFixedStep()) CHECK(clock.simTime() == clock.tick() * step);
        passed += clock.simDelta();
        CHECK_NEAR(clock.simTime(), passed, 1e-4f);
    }
    CHECK(clock.tick() > 0u);

    // A rate past either end is held to the range the clock honors.
    clock.setTickRate(0);
    CHECK(clock.fixedStep() == 1.0f / static_cast<float>(Config::MIN_TICK_RATE));
    clock.setTickRate(100000);
    CHECK(clock.fixedStep() == 1.0f / static_cast<float>(Config::MAX_TICK_RATE));
}

TEST("a long hitch runs the capped ticks, not a spiral") {
    Clock clock;
    clock.setTickRate(60);
    frameTicks(clock);

    sleepMs(400);
    const int ticks = frameTicks(clock);
    CHECK(ticks * clock.fixedStep() <= Config::MAX_FRAME_ACCUMULATOR + 1e-6f);
    CHECK(ticks >= static_cast<int>(Config::MAX_FRAME_ACCUMULATOR / clock.fixedStep()) - 1);
    // The time past the cap is gone, not owed to the next frame.
    CHECK(clock.fixedAlpha() < 1.0f);
}

TEST("time scale and the host's speed scale the ticks, and a shown menu holds them but for a step asked") {
    Clock clock;
    clock.setTickRate(60);
    frameTicks(clock);

    clock.setTimeScale(0.5f);
    clock.setHostScale(3.0f);
    sleepMs(10);
    frameTicks(clock);
    CHECK_NEAR(clock.simDelta(), std::min(clock.deltaTime() * 1.5f, Config::MAX_FRAME_ACCUMULATOR), 1e-6f);

    clock.setTimeScale(0.0f);
    sleepMs(50);
    CHECK(frameTicks(clock) == 0);
    CHECK(clock.simDelta() == 0.0f);

    clock.setTimeScale(1.0f);
    clock.setHostScale(1.0f);
    clock.setMenuShown(true);
    sleepMs(50);
    CHECK(frameTicks(clock) == 0);
    clock.requestStep(1);
    CHECK(frameTicks(clock) == 1);
    clock.setMenuShown(false);
    sleepMs(50);
    CHECK(frameTicks(clock) > 0);
}

TEST("a game's pause and the host's are each their writer's: the game resuming leaves the host's Pause standing") {
    Clock clock;
    GameClock game(clock);
    // The editor paused, then the game paused and resumed itself, as its own pause menu does.
    clock.setPaused(true);
    game.setPaused(true);
    game.setPaused(false);
    CHECK(clock.isPaused());
    CHECK(clock.isStopped());
    CHECK(!game.isPaused());

    // The editor's Play, under the game's own pause: still stopped, and the game's to let go.
    game.setPaused(true);
    clock.setPaused(false);
    CHECK(clock.isStopped());
    CHECK(game.isPaused());
    game.setPaused(false);
    CHECK(!clock.isStopped());
}
