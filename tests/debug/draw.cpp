// How long a debug drawing stays, and what is dropped past the cap.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <thread>
#include <utility>
#include <vector>

#include "debug/draw/debug_draw.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr float    FRAME = 1.0f / 60.0f;
constexpr uint64_t WORLD = 0;  ///< The epoch of a world that was never replaced.

void mark(DebugDraw& draw, float kind, float index, const DebugStyle& style = {}) {
    draw.line({kind, index, 0.0f}, {kind + 1.0f, index, 0.0f}, style);
}

size_t countOf(const DebugDraw& draw, float kind) {
    size_t count = 0;
    for (const DebugLine& line : draw.lines()) count += line.a.x == kind;
    return count;
}

void frame(DebugDraw& draw, float seconds = FRAME, uint64_t world = WORLD) {
    draw.collect(seconds, world);
    draw.endFrame();
}

} // namespace

TEST("a frame's drawing stands for that frame, a tick's until the next tick, a timed one for its game seconds") {
    DebugDraw draw;
    const float OWN = 1.0f, TICKED = 2.0f, TIMED = 3.0f;

    mark(draw, OWN, 0.0f);
    draw.beginTick();
    mark(draw, TICKED, 0.0f);
    draw.endTick();
    mark(draw, TIMED, 0.0f, DebugStyle().lasting(1.0f));
    draw.collect(0.5f, WORLD);
    CHECK(countOf(draw, OWN) == 1u);
    CHECK(countOf(draw, TICKED) == 1u);
    CHECK(countOf(draw, TIMED) == 1u);
    draw.endFrame();

    // No tick came in between, and half the timed one's second has passed.
    draw.collect(0.5f, WORLD);
    CHECK(countOf(draw, OWN) == 0u);
    CHECK(countOf(draw, TICKED) == 1u);
    CHECK(countOf(draw, TIMED) == 1u);
    draw.endFrame();

    // A tick that draws nothing still replaces the last tick's drawing. The timed one's second is over.
    draw.beginTick();
    draw.endTick();
    draw.collect(0.5f, WORLD);
    CHECK(draw.lines().empty());
    draw.endFrame();

    // Nothing collects this frame, and its own drawing ends with it.
    mark(draw, OWN, 1.0f);
    draw.endFrame();
    frame(draw);
    CHECK(draw.lines().empty());
}

TEST("an arrow, a circle, a cone and axes a micrometer across draw the whole shape, and with no direction no more than the arrow's shaft") {
    // How many lines each size draws, and whether every end is a number.
    const auto drawn = [](float size) {
        DebugDraw draw;
        const glm::vec3 at(1.0f, 2.0f, 3.0f);
        draw.arrow(at, at + glm::vec3(0.0f, 0.0f, size));
        draw.circle(at, glm::vec3(0.0f, size, 0.0f), 1.0f);
        draw.cone(at, glm::vec3(size, 0.0f, 0.0f), 0.5f);
        draw.axes(glm::mat4(glm::mat3(size)), 1.0f);
        draw.collect(FRAME, WORLD);
        const auto number = [](const glm::vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        bool numbers = true;
        for (const DebugLine& line : draw.lines()) numbers = numbers && number(line.a) && number(line.b);
        return std::make_pair(draw.lines().size(), numbers);
    };

    const auto whole = drawn(1.0f);
    CHECK(drawn(1e-6f) == whole);
    CHECK(drawn(0.0f) == std::make_pair(size_t{1}, true));
}

TEST("past the cap a frame drops what stood for seconds, then the last tick's, then its own oldest, and says so once") {
    DebugDraw draw;
    const float TIMED  = 1.0f, TICKED = 2.0f, OWN = 3.0f;
    const uint32_t MAX = DebugDraw::MAX_LINES;

    for (int i = 0; i < 10; ++i) mark(draw, TIMED, static_cast<float>(i), DebugStyle().lasting(10.0f));
    draw.beginTick();
    for (int i = 0; i < 10; ++i) mark(draw, TICKED, static_cast<float>(i));
    draw.endTick();
    frame(draw);
    CHECK(draw.lines().size() == 20u);

    // 15 past the cap: the ten timed lines are dropped, and then five of the tick's.
    for (uint32_t i = 0; i < MAX - 5; ++i) mark(draw, OWN, static_cast<float>(i));
    draw.collect(FRAME, WORLD);
    CHECK(draw.lines().size() == MAX);
    CHECK(countOf(draw, TIMED) == 0u);
    CHECK(countOf(draw, TICKED) == 5u);
    CHECK(countOf(draw, OWN) == MAX - 5);
    CHECK(draw.dropped() == 15u);
    draw.endFrame();

    // 8 past the cap: the tick's last five lines are dropped, and then the frame's first three.
    for (uint32_t i = 0; i < MAX + 3; ++i) mark(draw, OWN, static_cast<float>(i));
    draw.collect(FRAME, WORLD);
    CHECK(draw.lines().size() == MAX);
    CHECK(countOf(draw, TICKED) == 0u);
    CHECK(draw.lines().front().a.y == 3.0f);
    CHECK(draw.dropped() == 23u);
    draw.endFrame();
    CHECK(countInLog("debug lines in a frame") == 1);
}

TEST("the engine's shapes take only the room that the game's lines leave, and their first come first") {
    DebugDraw draw;
    draw.setShown(DebugCategory::Bounds, true);
    const float TIMED  = 1.0f, OWN = 2.0f, SHAPE = 3.0f;
    const uint32_t MAX = DebugDraw::MAX_LINES;
    const auto lastShape = [&] {
        float last = -1.0f;
        for (const DebugLine& line : draw.lines()) if (line.a.x == SHAPE) last = std::max(last, line.a.y);
        return last;
    };

    for (int i = 0; i < 10; ++i) mark(draw, TIMED, static_cast<float>(i), DebugStyle().lasting(10.0f));
    for (int i = 0; i < 10; ++i) mark(draw, OWN, static_cast<float>(i));
    for (uint32_t i = 0; i < MAX + 5; ++i) mark(draw, SHAPE, static_cast<float>(i), DebugCategory::Bounds);
    for (int i = 0; i < 10; ++i) mark(draw, OWN, static_cast<float>(i));
    draw.collect(FRAME, WORLD);
    CHECK(draw.lines().size() == MAX);
    CHECK(countOf(draw, TIMED) == 10u);
    CHECK(countOf(draw, OWN) == 20u);
    CHECK(lastShape() == static_cast<float>(MAX - 30 - 1));
    CHECK(draw.dropped() == 35u);
    draw.endFrame();

    // A shape stands for its frame, collected or not.
    mark(draw, SHAPE, 0.0f, DebugCategory::Bounds);
    draw.endFrame();
    draw.collect(FRAME, WORLD);
    CHECK(countOf(draw, SHAPE) == 0u);
    draw.endFrame();
}

TEST("what other threads draw before the frame collects shows with the frame's own") {
    DebugDraw draw;
    mark(draw, 1.0f, 0.0f);
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&draw, t] {
            for (int i = 0; i < 100; ++i) mark(draw, 2.0f + static_cast<float>(t), static_cast<float>(i));
        });
    }
    for (std::thread& worker : workers) worker.join();
    draw.collect(FRAME, WORLD);
    CHECK(draw.lines().size() == 401u);
    for (int t = 0; t < 4; ++t) CHECK(countOf(draw, 2.0f + static_cast<float>(t)) == 100u);
}

TEST("a replaced world takes what stood in it along: the timed, the last tick's and this frame's timed") {
    DebugDraw draw;
    mark(draw, 1.0f, 0.0f, DebugStyle().lasting(10.0f));
    draw.beginTick();
    mark(draw, 2.0f, 0.0f);
    draw.endTick();
    frame(draw);
    CHECK(draw.lines().size() == 2u);

    // The first is timed and goes with the replaced world. The second is the frame's own and still shows.
    mark(draw, 3.0f, 0.0f, DebugStyle().lasting(10.0f));
    mark(draw, 4.0f, 0.0f);
    draw.collect(FRAME, WORLD + 1);
    CHECK(draw.lines().size() == 1u);
    CHECK(countOf(draw, 4.0f) == 1u);
}
