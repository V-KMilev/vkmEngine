// What a loading screen waits for (ArrivalStages): each stage takes its due once, as the one before it closes, so work asked later holds none of them.

#include <cstdint>
#include <vector>

#include "core/frame/arrival/arrival_stages.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using Vkm::Test::countInLog;

namespace {

using Stage = ArrivalStages::Stage;

constexpr auto     FIRST = Stage::Programs;
constexpr auto     END   = Stage::Over;
constexpr uint64_t AHEAD = 3;  // What each source owes as a world comes.

constexpr int STAGES = static_cast<int>(END);

struct Restless {
    uint64_t asked = AHEAD;
    uint64_t done  = 0;

    std::vector<Stage> opened;

    void advance(ArrivalStages& stages, Stage first, Stage end) {
        stages.advance(
            first,
            end,
            [&](Stage stage) {
                opened.push_back(stage);
                return asked;
            },
            [&](Stage, uint64_t mark) { return static_cast<uint32_t>(mark > done ? mark - done : 0); }
        );
    }

    void frame(ArrivalStages& stages) {
        advance(stages, FIRST, END);
        ++asked;
        ++done;
    }
};

} // namespace

TEST("a world whose every source is asked more in every frame comes up in as many frames as each stage's due takes") {
    ArrivalStages stages;
    Restless world;
    int frames = 0;
    while (!stages.isOver() && frames < 1000) {
        world.frame(stages);
        ++frames;
        CHECK(world.asked - world.done == AHEAD);
    }
    // A stage is seen done in the frame that opens the next.
    CHECK(frames == STAGES * static_cast<int>(AHEAD) + 1);
    REQUIRE(world.opened.size() == static_cast<size_t>(STAGES));
    for (int i = 0; i < STAGES; ++i) CHECK(world.opened[static_cast<size_t>(i)] == static_cast<Stage>(i));
}

TEST("a stage is read only by who reads it, opens as the one before closes, and stages with nothing due pass in one frame") {
    ArrivalStages stages;
    Restless world;
    // The renderer reads none of its stages before the world's own are closed.
    world.advance(stages, Stage::Uploads, END);
    CHECK(stages.stage() == FIRST);
    CHECK(world.opened.empty());

    world.advance(stages, FIRST, Stage::Uploads);
    CHECK(stages.stage() == FIRST);
    CHECK(stages.left() == AHEAD);

    world.done = world.asked;
    world.advance(stages, FIRST, Stage::Uploads);
    CHECK(stages.stage() == Stage::Uploads);
    CHECK(stages.left() == 0);
    CHECK(world.opened.back() == Stage::Terrain);

    world.advance(stages, Stage::Uploads, END);
    CHECK(stages.isOver());
    CHECK(world.opened.size() == static_cast<size_t>(STAGES));
}

TEST_WITH_INFO_LOG("the log says each stage as it opens, with what it owes, and as it closes, and the one a world waits on has opened and not closed") {
    ArrivalStages stages;
    Restless world;
    // The first closes as its due is done, and the second opens.
    for (uint64_t i = 0; i <= AHEAD; ++i) world.frame(stages);
    REQUIRE(stages.stage() == Stage::Begun);
    CHECK(countInLog("Stage 'Programs' of the world's arrival opens, owing 3") == 1);
    CHECK(countInLog("Stage 'Programs' of the world's arrival closes after") == 1);
    CHECK(countInLog("Stage 'Begun' of the world's arrival opens, owing 3") == 1);
    CHECK(countInLog("Stage 'Begun' of the world's arrival closes") == 0);
}

TEST("a stage that owes the same at rest a second time, a tick apart or where the world's time stands, is miscounted, and one whose sources work, that is paid, or whose tick is still to come is not") {
    const auto owing = [](ArrivalStages& stages, uint32_t owed) {
        stages.advance(FIRST, END, [](Stage) { return uint64_t{0}; }, [&](Stage, uint64_t) { return owed; });
    };
    ArrivalStages stages;
    owing(stages, 2);
    CHECK(!stages.miscounted(false, 1, false));
    CHECK(!stages.miscounted(false, 2, false));
    // Seen at rest, then waited on for a tick.
    CHECK(!stages.miscounted(true, 2, false));
    CHECK(!stages.miscounted(true, 2, false));
    // Paid in part, which is seen anew.
    owing(stages, 1);
    CHECK(!stages.miscounted(true, 3, false));
    CHECK(stages.miscounted(true, 4, false));
    // Paid whole.
    owing(stages, 0);
    CHECK(!stages.miscounted(true, 5, false));

    ArrivalStages standing;
    owing(standing, 1);
    CHECK(!standing.miscounted(true, 0, true));
    CHECK(standing.miscounted(true, 0, true));
}

TEST("stages ended as they stand are over, and none opens after") {
    ArrivalStages stages;
    Restless world;
    world.frame(stages);
    REQUIRE(stages.left() > 0);
    stages.finish();
    CHECK(stages.isOver());
    CHECK(stages.left() == 0);
    world.frame(stages);
    CHECK(world.opened.size() == 1);
}
