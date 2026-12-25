# Work ahead of need

Some work would make a frame late if one frame did all of it: sending a picture to the graphics card, baking the sky, building a terrain. The engine cuts such work into small pieces and does a few in each frame, before anything needs them. Read this page before you add such work, or when a frame runs late because of it.

[Jobs](../reference/jobs.md) lists every kind of such work, lane by lane. [Add a job](../recipes/add-a-job.md) says how to add one.

## One budget a frame

`FrameWork` (`ctx.work`) holds the budget. Every kind of work ahead of need takes from the same one, so a frame with every kind at work pays one share, not one for each.

The budget is a share of the display's refresh (`FrameContext::refresh`). A display that names none, such as a host with no window, counts as 60 Hz (`DEFAULT_REFRESH`). The Engine begins the budget once a frame, before the Transform stage, once the screens have said whether they cover the frame (`FrameWork::beginFrame`, `SceneChange::covered`).

- **In play** the work takes `PLAY_SHARE` of the refresh of the CPU, and as much of the GPU. That is too little to be seen.
- **Under the loading screen or the splash**, which hide the whole frame, the work runs until `COVER_SHARE` of the refresh after the frame began (`Clock::frameBegan`), and the GPU gets as much. The rest of the refresh is for the cover's own draw and the present. A covered frame always gives the CPU at least the share of play, however slow its frames are. Under a loading screen the frame then rests until that end (`FrameWork::until`), so the cover moves evenly. A frame cap does not hold it, so a load takes no longer with one.
- **A world that stands still**, as in the editor out of play or in a paused game, is on screen. So it gets the share of play.

A piece that costs more than the budget still runs, one a frame, and that frame is late by it.

## Lanes

Each place in the frame that has such work keeps its jobs in a lane (`FrameLane`), up to `FrameWork::JOBS` of them. The owner adds each job once, with a priority and a name, before the lane first runs. Then it runs the lane once a frame against what is left of the budget (`FrameWork::run`). A lane runs its jobs from the lowest priority up. Jobs of one priority take turns at going first, frame by frame.

The lanes run in the order of the frame, so the earlier ones are served first:

1. `TerrainSystem`'s, in the Transform stage.
2. `VisibilitySystem`'s, in the Visibility stage.
3. The backend's, inside `GLBackend::render`:
   - The images' lane sends up the pictures that the splash and the loading screen draw. It runs first, as these pictures cover the checks and the uploads after it.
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

A meter is a kind of piece whose units cost alike, such as bytes copied, texels shaded, items drawn or plants listed. A job has up to `FrameWork::METERS` of them. Units count what the work is made of, never time, and so does the renderer's readiness (`RenderReadiness`). The engine times the pieces, so a job need not.

A job whose pieces must stay small bounds them itself, as by a band of bytes or a chunk. A job that needs the frame's inputs, such as the view or the asset graph, is lent them by its owner for its lane's run alone. An owner whose jobs are methods of its own holds them as `MemberJob`s.

## What a piece costs is learned

The engine does not predict what a piece costs from numbers measured once by hand, as those hold only on the machine that measured them. It learns the cost of each meter of each job from what its pieces took, on the machine it runs on. It learns the CPU's cost and the GPU's apart.

A cost has two parts: what a piece costs whatever it holds, and what each unit adds. Both are fitted by least squares to the measures (`CostFit`), and neither is below zero. The fit also learns how far its measures fall from their least-squares fit, as one standard error: its spread, the noise of its measures whichever costs it takes. A piece of a size far from those measured is doubted more.

- **The CPU's time** is read off the clock around each piece. A meter's first piece of each frame teaches its fit at once, so the fit sizes the rest of the turn. The pieces after it teach nothing: they are sized by what it took, so they come more often where it was cheap, and would teach the fit a cost below the one it has.
- **The GPU's time** is measured by the lane's timer around a meter's first run of pieces in a job's turn. It is read a few frames later, and nothing waits for it.
- **A measure the fit expects counts in full, and so do those before it.** One that falls further from the fit than noise would put one of its measures, where the count of them expected that far out is one, surprises it: those before it count less, just enough that it falls that far from the fit it makes. So a fit follows a cost that changes, and forgets nothing while the cost stays: a measure one doubt out, as a third of them are, is noise.
- **A cost that moves slowly moves the fit too.** Noise puts a measure on either side of the fit alike, so it puts a run of n of them on one side about once in 2^n measures. A run longer than the fit's measures would hold once says the cost moved: those before it count less, just enough that the run's shift of a piece's cost falls within its standard error. Each run is weighed once, when it grows that long.
- **A fit needs three measures to know its spread:** one for each part and one past them. Until then it has no spread of its own: it judges a measure by the costs its measures allow, and one past them is off by how far it passes them over the lesser of it and the cost it passes. A surprise that would leave the fit fewer than three keeps its shape instead, as three measures at the surprise's level, with their noise at that level: one measure says nothing of how a piece's cost grows with its units, and those before it do. The fit does not take a kept shape to tell the two parts apart until measures of two sizes since bear it out. Measures since it that surprise it, and with it are of two sizes, take its place.
- **The measure after a surprise that kept the fit's shape tells a stall from a change.** When the fit before the surprise expects it, or doubts it no more than the surprise's own fit does, the surprise was a stall, and that fit comes back without it. So a first use that stalled the driver costs the frames after it nothing.
- **Pieces whose sizes differ too little cannot tell the two parts apart.** Until a unit's cost passes its own standard error, the whole cost is taken for the units'.

The GPU is charged for each piece what its fit says and its doubt beside it, and while the fit cannot tell the two parts apart no less than a usual piece (`CostFit::charge`). The frame report shows this charge as an estimate, beside the GPU time the lane's timer measured. What a job learned it keeps for the whole run, world after world. Nothing seeds it.

Three simpler rules fall short.

- **The dearest cost per unit, and no less than the dearest piece, of a meter's last few measures** charges a large piece as if each of its units cost what a small piece's did, so frames that have the time for it refuse it.
- **The two parts fitted by least squares to the last few measures** cannot be told apart once those are all of one size, so a piece whose own cost is most of the budget keeps its least size. A frame then also runs far more of much smaller pieces than its share holds, as it charges them by their units.
- **The dearest of the last few measures, scaled up by units and never down,** charges a larger piece as if all its cost were its units', so such work stays at its least size too.

## A job's turn

A turn runs a job's pieces one after another while they fit: under a cover until the frame's end, in play until the CPU's share is spent. Each piece takes as many units as the time left holds after its cost per piece, their cost and its doubt together, by the CPU's fit. A piece that gives the GPU work is sized by the GPU's fit too.

Where the fits cannot size a piece, three rules decide.

- **While a fit cannot tell its two parts apart**, a piece takes what fits where that is at least twice the size of its newest measure. Otherwise it takes twice that size where the costs the fit allows say that twice fits. Where they do not, and more than half of it fits, it takes half in play, which saves the frame's time. Under the cover, where a frame may pass its end, and where a piece cannot be halved, it takes twice what fits, up to twice that size. So the next measure is of another size, and a cost per piece near the budget, taken for the units', does not keep the work to one unit a frame for good.
- **The frame's first piece runs whatever it costs**, and so does a piece of a meter that was refused for `PROGRESS_FRAMES` frames. So no meter starves. Such a piece takes enough units that a dear piece is not paid for a few of them, by its cost alone where its doubt passes the time.
- **A meter that the GPU has not measured** runs one smallest piece a frame until its GPU time is read, and only before any measured GPU work of the frame. In play the frame then gives the GPU nothing more. Under the cover the meters measured still fill the cover's share after it: the player watches the cover, so a frame takes one such piece for each new meter.

## Room is made before it is needed

A pool on the graphics card grows before it is full, so an upload ahead of need finds its room ready ([What the graphics card holds](../render/gpu-memory.md)). An upload ahead of need that still finds no room makes it first, as a piece of its job. A mesh's or a texture's piece is one band at the most (`BAND_BYTES`), so the CPU runs past the frame's end by one band's copy at the most. One that changed while its pieces came is the exception, as it goes up whole.

## Work on the thread pool

What the CPU can make off the frame, the thread pool makes (`addTask`, [threading](threading.md#the-pool)). A terrain chunk's levels and a tile's plants are made so, from a copy of the terrain around them (`TerrainWindow`). The frame's thread copies what a task reads, a piece at a time. The task writes its result alone, and its job publishes it on the frame's thread.

A job keeps no more tasks running than the pool has workers, or one where it has none, so the frame's thread copies no more ahead than the pool can take. Each job has its own room, so none waits for another's. Work whose input costs about as much to copy as the work itself stays on the frame's thread, a piece at a time, as a world's lightmap places do (`GLLightmaps`).

## Limits are design numbers

What content may hold is a number of its own, never worked out from what the work costs:

- `TerrainPlants::MAX_PLANT_DRAWS` is the most draws that the plants of every terrain make together, and `TerrainSystem::MAX_TILE_DRAWS` the most of one tile ([Inside terrain](../terrain/inside.md#plants)).
- Each piece has its own bound: `BAND_BYTES`, the page of objects that a world's objects and their lightmap places are sent in (`GLHeldObjects::PIECE`), `GLCubeConvolver::BAND_TEXELS`, and a lightmap's bands of `GLLightmapBaker::BAND_ROWS` rows.

## What the work spent

What the work spent is reported, never checked. `FrameWork::report` gives each job, by name, the most CPU time, GPU time and units it spent in one turn since `FrameWork::forgetWorst`. It gives the GPU time as charged, and as the lane's timer measured it. Each job's CPU time a frame is plotted in the profiler under its name ([profiling](../tools/testing.md#profiling-with-tracy)). A bench's report gives the most of each beside each run's frames ([measuring a change](../tools/testing.md#measuring-a-change)).

No test asserts what work costs. A test waits for the work itself, by what readiness or the job's owner says is still owed. It never waits for a count of frames or a time.

## Key files

- `src/engine/core/frame_job.h` - `FrameJob`, `FrameLane`, `GpuTimer`: what an owner of work holds
- `src/engine/core/frame_work.h` - `FrameWork`
- `src/engine/core/cost_fit.h` - `CostFit`: what it learns of each meter
- `src/engine/core/member_job.h` - `MemberJob`
- `src/backend/opengl/asset/gl_upload_sizes.h` - `BAND_BYTES`, `REGION_BANDS`, `FILL_MARK`, `PAGE_BYTES`, `RETIRE_FRAMES`
- `src/backend/opengl/frame/gl_gpu_timer.h` - `GLGpuTimer`
