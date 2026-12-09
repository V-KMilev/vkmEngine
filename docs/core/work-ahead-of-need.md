# Work ahead of need

Some work would make a frame late if one frame did all of it: sending a picture to the graphics card, baking the sky, building a terrain. The engine cuts such work into small pieces and does a few in each frame, before anything needs them. Read this page before you add such work, or when a frame runs late because of it.

[Jobs](../reference/jobs.md) lists every kind of such work, lane by lane. [Add a job](../recipes/add-a-job.md) says how to add one.

## One budget a frame

`FrameWork` (`ctx.work`) holds the budget. Every kind of work ahead of need takes from the same one, so a frame with every kind at work pays one share, not one for each.

The budget is a share of the display's refresh (`FrameContext::refresh`). A display that names none, such as a host with no window, counts as 60 Hz (`DEFAULT_REFRESH`). The Engine begins the budget once a frame, before the Transform stage, once the screens have said whether they cover the frame (`FrameWork::beginFrame`, `SceneChange::covered`).

- **In play** the work takes `PLAY_SHARE` of the refresh of the CPU, and as much of the GPU. That is too little to be seen.
- **Under the loading screen or the splash**, which hide the whole frame, the work runs until `COVER_SHARE` of the refresh after the frame began (`Clock::frameBegan`), and the GPU gets as much. The rest of the refresh is for the cover's own draw and the present. A covered frame always gives the CPU at least the share of play, however slow its frames are. Under a loading screen the frame then rests until that end (`FrameWork::until`), so the cover moves evenly.
- **A world that stands still**, as in the editor out of play or in a paused game, is on screen. So it gets the share of play.

A piece that costs more than the budget still runs, one a frame, and that frame is late by it.

## Lanes

Each place in the frame that has such work keeps its jobs in a lane (`FrameWork::Lane`), up to `FrameWork::JOBS` of them. The owner adds each job once, with a priority and a name, before the lane first runs. Then it runs the lane once a frame against what is left of the budget (`FrameWork::run`). A lane runs its jobs from the lowest priority up. Jobs of one priority take turns at going first, frame by frame.

The lanes run in the order of the frame, so the earlier ones are served first:

1. `TerrainSystem`'s, in the Transform stage.
2. `VisibilitySystem`'s, in the Visibility stage.
3. The backend's, inside `GLBackend::render`:
   - The programs' lane checks the programs built at startup, as the driver finishes them. Under the splash it stops once a check took longer than the budget, as the driver then builds each program only when it is asked for.
   - The assets' lane sends assets up, before the frame's draws that read them.
   - The backend's own lane runs after the frame's draw: the sky's bake, the stand-ins, then a covered world's objects and its warming.
   - The captures' lane runs last (`GLBackend::runBakes`), so it captures what the lane before it made ready in the same frame.
4. `SceneChange`'s, after the stages. So a scene's build under the loading screen takes what the others leave.
5. The Engine's own, last, which builds the prefabs that a server spawned (`Net/Spawns`).

The editor has two more, each run when a preview is asked for: the pictures' (`PreviewCache`) and the making of their studio (`GLStudio`).

A lane whose jobs give the GPU work is made with its backend's timer (`GpuTimer`; the OpenGL backend's is `GLGpuTimer`). A lane with no timer, or with one that times nothing, counts the CPU alone.

## Jobs and pieces

A job (`FrameJob`) is one kind of such work, done in pieces. It has two methods:

- **`next()`** names the next piece, and does none of it. It says which meter the piece is counted in, how many units its smallest piece has, and whether it gives the GPU work. It names none while it can do nothing now.
- **`run(most)`** does one piece, of at least the smallest piece's units and at most `most`. It returns the units it did. A job that does none has waited, and its turn ends.

A meter is a kind of piece whose units cost alike, such as bytes copied, texels shaded, items drawn or plants listed. A job has up to `FrameWork::METERS` of them. Units count what the work is made of, never time, and so does the renderer's readiness (`RenderReadiness`). A job measures nothing itself.

A job whose pieces must stay small bounds them itself, as by a band of bytes or a chunk. A job that needs the frame's inputs, such as the view or the asset graph, is lent them by its owner for its lane's run alone. An owner whose jobs are methods of its own holds them as `MemberJob`s.

## What a piece costs is learned

The engine does not predict what a piece costs from numbers measured once by hand, as those hold only on the machine that measured them. It learns the cost of each meter of each job from what its pieces took, on the machine it runs on. It learns the CPU's cost and the GPU's apart.

A cost has two parts: what a piece costs whatever it holds, and what each unit adds. Both are fitted by least squares to the measures (`FrameWork::Lane::Fit`), and neither is below zero.

- **The CPU's time** is read off the clock around each piece. A meter's first piece teaches it at once.
- **The GPU's time** is measured by the lane's timer around a meter's first run of pieces in a job's turn. It is read a few frames later, and nothing waits for it.
- **A new measure counts more than the old ones.** Each one makes those before it count `FALL` less, and one far from the fit makes them count less still. So a fit follows clocks that change, and soon forgets a first use that stalled the driver.
- **Pieces of one size cannot tell the two parts apart** (`APART`). Until their sizes differ, the whole cost is taken for the units'.

The GPU is charged for each piece what its fit says, and no less than the fit may be wrong by (`FrameWork::Lane::Fit::charge`). What a job learned it keeps for the whole run, world after world. Nothing seeds it.

## A job's turn

A turn runs a job's pieces one after another while they fit: under a cover until the frame's end, in play until the CPU's share is spent. Each piece takes as many units as the time left holds after its cost per piece, by the CPU's fit. A piece that gives the GPU work is sized by the GPU's fit too.

Where the fits cannot size a piece, four rules decide.

- **A piece grows only so far.** A young fit may take units for nearly free, so a piece takes no more units than would cost `OVERRUN` times the time left, or `OVERRUN` times the meter's usual piece where that is more.
- **While a fit cannot tell its two parts apart**, a piece near the usual size takes half of it at the most, or twice it where half is no smaller or below the piece's least. Otherwise a cost per piece near the budget, taken for the units', would hold the work to one unit a frame for good.
- **The frame's first piece runs whatever it costs**, and so does a piece of a meter that was refused for `PROGRESS_FRAMES` frames. So no meter starves. Such a piece takes enough units that a dear piece is not paid for a few of them.
- **A meter that the GPU has not measured** runs its smallest pieces, and only before any measured GPU work of the frame. In play it runs one, and the frame then gives the GPU nothing more. Under the cover, which hides a late GPU, it runs as many as the CPU's time holds.

## Room is made before it is needed

A pool on the graphics card grows before it is full, so an upload ahead of need finds its room ready ([What the graphics card holds](../render/gpu-memory.md)). An upload ahead of need that still finds no room makes it first, as a piece of its job. A mesh's or a texture's piece is one band at the most (`BAND_BYTES`), so the CPU runs past the frame's end by one band's copy at the most.

## Work on the thread pool

What the CPU can make off the frame, the thread pool makes (`addTask`, [threading](threading.md#the-pool)). A terrain chunk's levels and a tile's plants are made so, from a copy of the terrain around them (`TerrainWindow`). The frame's thread copies what a task reads, a piece at a time. The task writes its result alone, and its job publishes it on the frame's thread.

A job keeps no more tasks running than the pool has workers, so the frame's thread copies no more ahead than the workers can take. Each job has its own room, so none waits for another's. Where the pool has no workers, the job runs its task on the frame's thread. Work whose input costs about as much to copy as the work itself stays on the frame's thread, a piece at a time, as a world's lightmap places do (`GLLightmaps`).

## Limits are design numbers

What content may hold is a number of its own, never worked out from what the work costs:

- `TerrainPlants::MAX_PLANT_DRAWS` is the most draws that the plants of every terrain make together, and `TerrainSystem::MAX_TILE_DRAWS` the most of one tile ([Inside terrain](../terrain/inside.md#plants)).
- Each piece has its own bound: `BAND_BYTES`, the page of objects that a world's objects and their lightmap places are sent in (`GLHeldObjects::PIECE`), `GLCubeConvolver::BAND_TEXELS`, and a lightmap's bands of `GLLightmapBaker::BAND_ROWS` rows.

## What the work spent

What the work spent is reported, never checked. `FrameWork::report` gives each job, by name, the most CPU time, GPU time and units it spent in one turn since `FrameWork::forgetWorst`. Its GPU time is the estimate. Each job's CPU time a frame is plotted in the profiler under its name ([profiling](../tools/testing.md#profiling-with-tracy)). A bench's report gives the most of each beside each run's frames ([measuring a change](../tools/testing.md#measuring-a-change)).

No test asserts what work costs. A test waits for the work itself, by what readiness or the job's owner says is still owed. It never waits for a count of frames or a time.

## Key files

- `src/engine/core/frame_work.h` - `FrameWork`, `FrameJob`, `GpuTimer`
- `src/engine/core/member_job.h` - `MemberJob`
- `src/backend/opengl/asset/gl_upload_sizes.h` - `BAND_BYTES`, `REGION_BANDS`, `FILL_MARK`, `PAGE_BYTES`, `RETIRE_FRAMES`
- `src/backend/opengl/frame/gl_gpu_timer.h` - `GLGpuTimer`
