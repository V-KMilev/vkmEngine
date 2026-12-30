// Where walls stand between the probes of a volume, from how far each of them sees toward its neighbors.

#include <vector>

#include <glm/glm.hpp>

#include "system/render/probe_walls.h"

#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a wall stands where the two probes at the ends of a way see it, and parts their light the more, the more of the way it holds back") {
    struct Way {
        glm::vec2  ahead;     // Where the first sees a wall toward the second, and how much of the way that holds back,
        glm::vec2  behind;    // and the same of the second back.
        glm::ivec2 expected;  // The place, and how sharply it parts, in steps.
    };
    constexpr glm::vec2 NOTHING(0.0f);
    const Way ways[] = {
        // As thin as paper, and measured a little off.
        {{0.5f, 1.0f}, {0.505f, 1.0f}, {127, 255}},
        // A thick one: the two sides blend inside it.
        {{0.3f, 1.0f}, {0.4f, 1.0f}, {115, 191}},
        // Only the first is shut in, as the second sees past the end of the wall.
        {{0.2f, 1.0f}, {0.7f, 0.6f}, {64, 242}},
        // One with a door in it still parts nearly all, a low wall less, and a post nothing.
        {{0.4f, 0.65f}, {0.6f, 0.5f}, {102, 251}},
        {{0.4f, 0.3f}, {0.6f, 0.1f}, {102, 194}},
        {{0.4f, 0.2f}, {0.6f, 0.1f}, {0, 0}},
        {NOTHING, NOTHING, {0, 0}},
        // So askew that each sees the wall behind where the other does.
        {{0.7f, 1.0f}, {0.6f, 1.0f}, {0, 0}},
        // One alone sees it, as the other stands in it: just behind the face.
        {{0.4f, 1.0f}, NOTHING, {105, 255}},
        {NOTHING, {0.4f, 1.0f}, {150, 255}},
        // The other lies right on the face.
        {{1.0f, 1.0f}, NOTHING, {255, 255}},
        {NOTHING, {1.0f, 1.0f}, {0, 255}},
    };
    // Along each axis, X fastest: the way is from cell 0 to the next one there.
    for (int axis = 0; axis < 3; ++axis) {
        glm::uvec3 grid(1);
        grid[axis] = 2;
        for (const Way& way : ways) {
            std::vector<ProbeSight> sights(2);
            sights[0].ahead[axis]        = way.ahead.x;
            sights[0].closesAhead[axis]  = way.ahead.y;
            sights[1].behind[axis]       = way.behind.x;
            sights[1].closesBehind[axis] = way.behind.y;
            const std::vector<ProbeWalls> walls = probeWalls(sights, grid);
            REQUIRE(walls.size() == 2u);
            glm::ivec3 place(0);
            glm::ivec3 closes(0);
            place[axis]  = way.expected.x;
            closes[axis] = way.expected.y;
            CHECK(glm::ivec3(walls[0].place) == place);
            CHECK(glm::ivec3(walls[0].closes) == closes);
            CHECK(glm::ivec3(walls[1].closes) == glm::ivec3(0));
        }
    }
}
