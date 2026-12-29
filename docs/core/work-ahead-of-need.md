# Work ahead of need

Some work would make a frame late if one frame did all of it: sending a picture to the graphics card, baking the sky, building a terrain. The engine cuts such work into small pieces and does a few in each frame, before anything needs them. Read this page before you add such work, or when a frame runs late because of it.

[Jobs](../reference/jobs.md) lists every kind of such work, lane by lane. [Add a job](../recipes/add-a-job.md) says how to add one.

## One budget a frame

`FrameWork` (`ctx.work`) holds the budget. Every kind of work ahead of need takes from the same one, so a frame with every kind at work pays one share, not one for each.

The budget is a share of how long a frame lasts. That is the display's refresh (`FrameContext::refresh`), and a display that names none, such as a host with no window, counts as 60 Hz (`DEFAULT_REFRESH`). The Engine begins the budget once a frame, before the Transform stage, once the screens have said whether they cover the frame (`FrameWork::beginFrame`, `SceneChange::covered`).

- **In play** the work takes `PLAY_SHARE` of a frame of the CPU, and as much of the GPU. That is too little to be seen. A game that draws more frames than the display shows has shorter ones, so there the last frame's own length counts. A second of play then gives the work as much time at any frame rate.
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
   - The backend's own lane runs after the frame's draw: the sky's bake, the clouds and the ground under the snow, the stand-ins, then a covered world's objects and its warming.
   - The captures' lane runs last (`GLBackend::runBakes`), so it captures what the lane before it made ready in the same frame.
4. `SceneChange`'s, after the stages. So a scene's build under the loading screen takes what the others leave.
5. The Engine's own, last, which builds the prefabs that a server spawned (`Net/Spawns`).

The editor has two more, each run when a preview is asked for: the pictures' (`PreviewCache`) and the making of their studio (`GLStudio`).

A lane whose jobs give the GPU work is made with its backend's timer (`GpuTimer`; the OpenGL backend's is `GLGpuTimer`). A lane with no timer, or with one that times nothing, counts the CPU alone.

## Jobs and pieces

A job (`FrameJob`) is one kind of such work, done in pieces. It is two methods of its owner:

- **`next`** names the next piece, and does none of it. It says which meter the piece is counted in, how many units its smallest piece has, and whether it gives the GPU work. It names none while it can do nothing now.
- **`run`**, given `most`, does one piece, of at least the smallest piece's units and at most `most`. It returns the units it did. A job that does none has waited, and its turn ends.

A meter is a kind of piece whose units cost alike, such as bytes copied, texels shaded, items drawn or plants listed. A job has up to `FrameWork::METERS` of them. Units count what the work is made of, never time, and so does the renderer's readiness (`RenderReadiness`). The engine times the pieces, so a job need not.

A job whose pieces must stay small bounds them itself, as by a band of bytes or a chunk. A job that needs the frame's inputs, such as the view or the asset graph, is lent them by its owner for its lane's run alone.

## What a piece costs is learned

The engine does not predict what a piece costs from numbers measured once by hand, as those hold only on the machine that measured them. It learns the cost of each meter of each job from what its pieces took, on the machine it runs on. It learns the CPU's cost and the GPU's apart.

A cost has two parts: what a piece costs whatever it holds, and what each unit adds. Two pieces of different sizes tell them apart, as a line through two points does (`PieceCost`). So a meter keeps two measures: its newest piece, and an earlier one of another size. The two parts are read off them once one is at least twice as large as the other. Until then the whole cost counts as the piece's own.

- **The CPU's time** is read off the clock around each piece. Only a meter's first piece of each frame is learned, and it sizes the rest of the turn at once. The pieces after it are sized by what it took, so they come more often where it was cheap, and would teach a cost below the true one.
- **The GPU's time** is measured by the lane's timer around a meter's first run of pieces in a job's turn. It is read a few frames later, and nothing waits for it.
- **The first piece, and one that took over twice what was expected,** start the learning anew. The driver may have stalled once, or the cost may have changed for good, and one piece cannot tell which. So it sizes the next piece alone, and the pieces after that are measured afresh. After a stall the pieces are back at their size within a few frames, and a real change is met by the next piece.
- **How much the costs vary is not remembered.** Where one piece costs ten or a hundred times as much as the next, and nothing tells which, a frame runs over its share more often. So a job whose units differ that much says their cost in its units, or gives them out one at a time.
- **A piece too short for its clock** reads as no time at all. That tells nothing beside a piece that was timed. Where nothing was timed yet, the next piece takes twice as many units at the most.

The GPU is charged for each piece what was learned of it, and a piece larger than the newest as if all the newest's cost were its units'. The frame report shows this charge as an estimate, beside the GPU time the lane's timer measured. What a job learned it keeps for the whole run, world after world. Nothing seeds it.

## A job's turn

A turn runs a job's pieces one after another while they fit: under a cover until the frame's end, in play until the CPU's share is spent. Each piece takes the units that the time left holds after the piece's own cost. A piece that gives the GPU work is sized by the GPU's cost too. It never takes over twice the units of the larger of the two pieces measured, unless more fit even if all of that piece's cost were its units'. So two parts that were read wrong make no piece far too long.

Three more rules decide where that sizes no piece, or a poor one.

- **While the two parts are not told apart**, a piece whose double may not fit is halved, and one that cannot be halved is doubled. So the next measure is of another size, and a dear piece does not keep its work at one unit a frame for good.
- **The frame's first piece runs whatever it costs**, and so does a piece of a meter that was refused for `PROGRESS_FRAMES` frames. So no meter starves. Under the cover such a piece takes at least as much time for its units as it costs besides them, and in play all the time left where its own cost passes that. So a dear piece is not paid for a few units.
- **A meter that the GPU has not measured** runs one smallest piece a frame until its GPU time is read, and only before any measured GPU work of the frame. In play the frame then gives the GPU nothing more. Under the cover the meters measured still fill the cover's share after it: the player watches the cover, so a frame takes one such piece for each new meter.

## Room is made before it is needed

A pool on the graphics card grows before it is full, so an upload ahead of need finds its room ready ([What the graphics card holds](../render/gpu-memory.md)). An upload ahead of need that still finds no room makes it first, as a piece of its job. A mesh's or a texture's piece is one band at the most (`BAND_BYTES`), so the CPU runs past the frame's end by one band's copy at the most. One that changed while its pieces came is the exception, as it goes up whole.

## Work on the thread pool

What the CPU can make off the frame, the thread pool makes (`addTask`, [threading](threading.md#the-pool)). A terrain chunk's levels and a tile's plants are made so, from a copy of the terrain around them (`TerrainWindow`). The frame's thread copies what a task reads, a piece at a time. The task writes its result alone, and its job publishes it on the frame's thread.

In play a job keeps no more tasks running than the pool has workers, or one where it has none, so the frame's thread copies no more ahead than the pool can take. Behind the loading screen a terrain begins as many as the frame has time for ([Inside terrain](../terrain/inside.md)). Each job has its own room, so none waits for another's. Work whose input costs about as much to copy as the work itself stays on the frame's thread, a piece at a time, as a world's lightmap places do (`GLLightmaps`).

## Limits are design numbers

What content may hold is a number of its own, never worked out from what the work costs:

- `TerrainPlants::MAX_PLANT_DRAWS` is the most draws that the plants of every terrain make together, and `TerrainSystem::MAX_TILE_DRAWS` the most of one tile ([Inside terrain](../terrain/inside.md#plants)).
- Each piece has its own bound: `BAND_BYTES`, the page of objects that a world's objects and their lightmap places are sent in (`GLHeldObjects::PIECE`), `GLCubeConvolver::BAND_TEXELS`, and a lightmap's bands of `GLLightmapBaker::BAND_ROWS` rows.

## What the work spent

What the work spent is reported, never checked. `FrameWork::report` gives each job, by name, the most CPU time, GPU time and units it spent in one turn since `FrameWork::forgetWorst`. It gives the GPU time as charged, and as the lane's timer measured it. Each job's CPU time a frame is plotted in the profiler under its name ([profiling](../tools/testing.md#profiling-with-tracy)). A bench's report gives the most of each beside each run's frames ([measuring a change](../tools/testing.md#measuring-a-change)).

No test asserts what work costs. A test waits for the work itself, by what readiness or the job's owner says is still owed. It never waits for a count of frames or a time.

## Key files

- `src/engine/core/frame_job.h` - `FrameJob`, `FrameLane`, `GpuTimer`: what an owner of work holds
- `src/engine/core/frame_work.{h,cpp}` - `FrameWork`, and `PieceCost`: what it learns of each meter
- `src/backend/opengl/asset/gl_upload_sizes.h` - `BAND_BYTES`, `REGION_BANDS`, `FILL_MARK`, `PAGE_BYTES`, `RETIRE_FRAMES`
- `src/backend/opengl/frame/gl_gpu_timer.h` - `GLGpuTimer`
