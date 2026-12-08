// What a copy of the frames' objects holds from frame to frame (GLHeldObjects), and the runs in which a frame writes them again (GLObjectRuns).

#include <cstdint>
#include <utility>
#include <vector>

#include "core/frame/render_objects.h"
#include "storage/gl_held_objects.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

RenderObjects objectsOf(uint32_t count) {
    RenderObjects objects;
    objects.draws.resize(count);
    objects.serial = 1;
    return objects;
}

void next(RenderObjects& objects, std::vector<uint32_t> changed = {}) {
    ++objects.serial;
    objects.allChanged = false;
    objects.changed    = std::move(changed);
}

} // namespace

TEST("objects changed near each other are sent as one run, those far apart as their own, and more runs than a frame copies as one") {
    GLObjectRuns runs;
    const auto gathered = [&] { return std::vector<GLObjectRuns::Run>(runs.begin(), runs.end()); };
    using Runs = std::vector<GLObjectRuns::Run>;
    CHECK(gathered().empty());

    constexpr uint32_t GAP = GLObjectRuns::GAP;
    for (const uint32_t object : {3u, 4u, 4u + GAP, 5u + 2 * GAP}) runs.add(object);
    CHECK(gathered() == Runs({{3, 5 + GAP}, {5 + 2 * GAP, 6 + 2 * GAP}}));

    runs.clear();
    const auto most = static_cast<uint32_t>(GLObjectRuns::MOST);
    for (uint32_t run = 0; run < most; ++run) runs.add(7 + run * 2 * GAP);
    CHECK(gathered().size() == GLObjectRuns::MOST);
    runs.add(7 + most * 2 * GAP);
    CHECK(gathered() == Runs({{7, 8 + most * 2 * GAP}}));
}

TEST("a copy of the frames' objects holds those written as long as each frame follows on, loses those gone from the end, and is begun again for a frame that does not or another source, its first fill over until another world's") {
    using Follow = GLHeldObjects::Follow;
    constexpr uint32_t PIECE = GLHeldObjects::PIECE;
    RenderObjects objects    = objectsOf(PIECE + 10);
    GLHeldObjects held;
    CHECK(!held.isComplete());
    CHECK(held.follow(objects) == Follow::Again);
    CHECK(held.piece() == PIECE);
    held.markWritten(objects, PIECE);
    CHECK(held.piece() == 10u);
    CHECK(held.done() == PIECE);

    // Followed half held, the rest still missing.
    next(objects, {5});
    CHECK(held.follow(objects) == Follow::Changed);
    CHECK(held.follow(objects) == Follow::Still);
    CHECK(held.done() == PIECE);
    held.markWritten(objects, PIECE + 10);
    CHECK(held.isCompleteFor(objects));

    // A frame not taken yet is not held, though nothing changed in it.
    next(objects);
    CHECK(!held.isCompleteFor(objects));
    CHECK(held.follow(objects) == Follow::Still);
    CHECK(held.isCompleteFor(objects));

    // The last ones gone, which no list names, then as many come again.
    objects.draws.resize(PIECE);
    next(objects);
    CHECK(held.follow(objects) == Follow::Changed);
    CHECK(held.done() == PIECE);
    CHECK(held.isComplete());
    objects.draws.resize(PIECE + 10);
    next(objects, {PIECE});
    CHECK(held.follow(objects) == Follow::Changed);
    CHECK(held.piece() == 10u);
    held.markWritten(objects, PIECE + 10);

    // Begun again: a frame missed, a world listed whole, another source.
    CHECK(held.isFirstFill());
    next(objects);
    next(objects);
    CHECK(held.follow(objects) == Follow::Again);
    CHECK(!held.isFirstFill());
    held.markWritten(objects, PIECE + 10);
    next(objects);
    objects.allChanged = true;
    CHECK(held.follow(objects) == Follow::Again);
    held.markWritten(objects, PIECE + 10);
    next(objects);
    CHECK(held.follow(objects, 1) == Follow::Again);
    CHECK(held.done() == 0u);
    CHECK(!held.isFirstFill());

    // Another world's copy.
    held = {};
    CHECK(held.isFirstFill());
    CHECK(held.follow(objects, 1) == Follow::Again);
    CHECK(held.isFirstFill());
}
