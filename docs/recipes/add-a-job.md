# Add a job

A job is work that is done ahead of time, a small piece in each frame, so that no frame has to do all of it at once. Building the ground is a job, and so is sending textures to the graphics card. Use this recipe when something would make one frame long.

The example is the job of `VisibilitySystem` that makes room in its lists before the objects arrive: `src/engine/system/visibility/visibility_system.cpp`.

**1. Find the pieces.** Split the work into pieces, and let each leave a whole state behind. Count a piece in units of what the work is made of, such as bytes, objects or texels, and never in time. The engine measures how long the pieces take and gives each frame as many as fit. When the thread pool can do the work from a copy of its input, the job only hands out the copies and takes the results ([Threading](../core/threading.md#the-pool)).

**2. Write two methods.** The first says what the next piece is, and does no work. With nothing to do it names none. Say in a comment at its declaration what a piece is, as the list of jobs shows its first sentence:

<!-- snippet: ../../src/engine/system/visibility/visibility_system.cpp -->
```cpp
std::optional<FrameJob::Piece> VisibilitySystem::nextColumnPage() {
    bool wanted = false;
    forEachColumn([&](auto& column) { wanted = wanted || column.capacity() < m_ahead; });
    if (!wanted) return std::nullopt;
    return FrameJob::Piece{};
}
```

The second does one piece, of `most` units or fewer, and returns how many it did:

<!-- snippet: ../../src/engine/system/visibility/visibility_system.cpp -->
```cpp
uint64_t VisibilitySystem::makeColumnPages(uint64_t most) {
    uint64_t made = 0;
    forEachColumn([&](auto& column) {
        for (; made < most && column.capacity() < m_ahead; ++made) column.reserve(column.capacity() + 1);
    });
    return made;
}
```

**3. Put it in a lane.** A lane is a list of jobs that one place in the frame runs (`src/engine/core/frame_work.h`). A `MemberJob` (`src/engine/core/member_job.h`) makes a job of the two methods. The owner has both as members, here a `MemberJob<VisibilitySystem>` and a `FrameWork::Lane`, and joins them when it is made:

<!-- snippet: ../../src/engine/system/visibility/visibility_system.cpp -->
```cpp
    : m_columns(*this, &VisibilitySystem::nextColumnPage, &VisibilitySystem::makeColumnPages)
{
    m_lane.add(m_columns, 0, "VisibilitySystem/Columns");
}
```

The number is the priority, and the lowest runs first. Then run the lane once in each frame, with `ctx.work.run(m_lane)`. When the owner has a lane already, add the job to it. A piece that cannot be split, or that the graphics card works on, says so in its `Piece`.

**4. Check:**

- **Make sure that nothing waits for the job.** What needs its result early does without it, or makes it then.
- **Write a test** that waits for the work, and never for a number of frames or a time ([Add a test](add-a-test.md)).
- **Make the list of jobs again:** `python3 tests/docs/reference.py`.
- **Read [Work ahead of need](../core/work-ahead-of-need.md)** for how the budget is shared and how the cost of a piece is learned.
