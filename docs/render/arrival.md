# Behind the loading screen

This page says how a world comes up behind the loading screen: the stages it passes, and the first draws and first touches that are paid there, so that play does not pay them. Read it before you change what a world waits for, or when the first frames of play stutter.

How the frame runs is in [Inside the renderer](inside.md). How a scene is asked for and loaded is in [Inside io](../io/inside.md#loading-a-scene).

## The stages

A world comes up in a fixed order of stages (`ArrivalStages`, `core/frame/arrival/arrival_stages.h`), and the loading screen lifts when the last is over. A stage opens once, as the one before it closes. As it opens, it takes what the world holds then as its due. It closes when that is done. What the world asks for later belongs to play, and the screen does not wait for it. So a world that changes something in every frame holds the screen no longer than one that rests.

| Stage | It waits for |
|-------|--------------|
| Programs | The renderer's programs, compiled |
| Begun | A frame of the world, with a tick unless its time stands, in which its behaviors could start (`Clock::isWorldWaiting`), and in a server's world its first snapshot (`NetSession::awaitsSnapshot`) |
| Loads | The meshes and textures that were loading, landed or failed |
| Terrain | What the terrains owed |
| Uploads | The assets that waited to go up |
| Sky | The light of the sky the world showed |
| StandIns | The stand-ins, under the settings the world had |
| Gathered | A frame that gathered what the world draws: the cull does not run before, as nothing would be drawn from it (`RenderReadiness::readsWorld`) |
| Objects | The objects the world had, sent up and placed in the lightmaps |
| Warming | The first touch of each material and mesh they are drawn with |
| Captures | The irradiance volume, the probes and the lightmaps, each baked once as the world stood, and then the textures let go of by their end, all freed |

A stage keeps what it took as a mark: a number by which its source can say how much of the work asked for up to then is left. Such marks are the newest load's number, how many assets were ever queued (`GLAssetMirror::queued`), and the number of the sky's bake. No source is asked whether it owes nothing now, as a running world may never come to that.

`SceneChange` makes the stages of each world that comes, and reads the stages before Uploads after each frame. The backend is lent them (`RenderView::arrival`), and reads the others in the frames it draws (`GLBackend::advance`). A minimized window draws no frames, so it keeps the screen until it is back. Where no loading screen or no renderer draws, a world is ready after its terrains, and on a server, which makes nothing of them to draw, after its loads.

The stages belong to one world (`Scene::epoch`). Where another world takes its place before it is up, they begin again. A load that fails leaves them as they were, so the world that stands goes on from the stage it had reached.

**No clock ends a stage.** Each ends by what it waits for. A load, a build or a task also lands when it fails or throws, and a chunk made for a ground that was replaced counts as made (`TerrainFrame::dropped`). The log names each stage as it opens, with what it owes, and as it closes, with how long it took. It also names each scene file as its read begins. So the last stage in the log is the one that a world that never shows waits for. While a world is held, its game and its host go on: a quit, the window's close button, a scene asked for and a network session all work at every stage.

Tests and development builds stop at a stage that owes the same twice at rest, a tick apart (`ArrivalStages::miscounted`). At rest means that nothing loads, no job wants a piece of the frame's work, the renderer rests (`RenderReadiness::rests`), no terrain is being made, and no server owes the first word of its world. That wait ends with the session, when the server is silent or refuses. Such a count would keep the screen up for ever.

What the screen shows comes from the same stages (`SceneChange::publish`), a few of them to each of its steps ([The loading screen](../ui/inside.md#the-loading-screen)). The count that the editor's notice and the bench give is what is done of a step, out of all that it was found to owe. The counts that `RenderBackend::readiness()` gives are for the editor's chip and for the pictures that an agent takes, and the screen waits for none of them but the startup programs'.

## First draws and first touches

The first use of a thing has two costs, and both are paid where nothing shows:

- **A program's first draw in a state.** A driver finishes a program when it first draws in a state: the target's formats and samples, the blend, the vertex streams. It keeps what it made in a cache for later runs, which is cold after an install or a driver update. The stand-ins pay this.
- **The first touch of memory.** The memory that a draw reads, a material's block and maps and a mesh's range of its page, is made ready when it is first touched. The warming pays this.

## The stand-ins

The stand-ins (`GLStandIns`) draw every program that a pass draws content with, in the state that the frame's settings draw it in. They are a small world of the backend's own, with its own asset graph, mirror and object buffer. It holds a mesh of each vertex layout, a material of each kind in each bucket it draws in, a posed mesh, a shadowed sun, spot and lamp, outlines, a decal, particles of each blend, and water that is still, under waves and at a waterline. All of it stands in fog, under a procedural sky of its own, whatever sky the world has. Its model and materials are engine files that every game carries (`EngineStandIns`).

The stand-ins are drawn in slices through every pass but the chrome's, as many items a frame as the budget allows (the `Render/StandIns` job, [Work ahead of need](../core/work-ahead-of-need.md)). The frame's chrome is drawn over them, on black. A slice holds one kind of item: the passes', the water's or the bakes'. Each kind is counted in a meter of its own (`GLStandIns::next`), as a water item makes the water's fields and shore textures, and a bake's item runs the bake's programs. So the frame's work learns the cost of each kind apart, and a slice takes as many of its kind as fit, one at the least.

- **The last items run every bake's programs**, each through its owner, as its bakes run them (`GLLightmapBaker::warm`, `GLIrradianceBaker::warm`, `GLProbeBaker::warm`, `GLSky::warm`). They draw on targets of one texel or for one probe, in slices of their own whose sun casts nothing, so no capture's sun map is made for them. They run once a run, as no bake's programs depend on the settings.
- **The stand-ins' mirror uploads through the backend's programs** (`GLAssetPrograms`). So no upload in play is the first to run one of them.
- **Each slice runs the passes that the settings turn on, and the fog.** So the first use of those is paid there too: the exposure's histogram, the occlusion cull, the upscale and the fog's volume. The exposure forgets what it measured of the stand-ins. The cull's verdicts on them are the next frame's first guess, which its second draw corrects.

The stand-ins draw only where nothing of the world shows: under the loading screen, under the splash while the program checks are quick, and as black in a run's frames before a world first shows. A slow check means that the driver builds the programs cold, and the splash must not stall.

What they drew holds for the backend's life. A change of what the settings draw owes them again, from the first item, drawn when nothing of the world next shows. Such a change is one of the samples (`msaaSamples`), or of a pass that a setting turns on (`ssr`, `gtao`, `bloom`, `autoExposure`, `occlusionCulling`, a `renderScale` under 1). A setting that only sets a uniform, a sampler or a target's size owes nothing (`GLStandIns::shapeOf`). A round under way goes on to its end first, so settings changed in every frame leave no round unfinished.

What their draws make is made in every game. Most of it is kept for the run, such as the scratch target, the particles' half-size targets and the procedural sky's tables. The fog's volume and the water's fields and shore textures are let go of in a world without fog or water, and the stand-ins' own world after each round ([What is let go](gpu-memory.md#what-is-let-go)).

## Warming

Warming is a world's first touch, behind the loading screen. What a world adds past the stand-ins is its own data, which a frame first touches as it draws it: its materials' blocks and maps, and its meshes' ranges of the pool's pages.

So as the stage opens, the world's objects are walked (`GLWarming::begin`), and one is listed for each material or mesh that the warming has not drawn yet. Slices draw the listed objects in turn, as many as the budget allows (the `Render/Warming` job). An object that adds nothing new is not drawn. What only the eye sees, such as a player's arms, is walked too while it is in view. Where the objects change before the last slice, what is still owed is listed again from the objects that the world has then (`GLWarming::follow`). What the change adds is not owed. So the frame that first shows the world touches none of its materials and meshes for the first time. The editor's Play warms nothing.

## The objects

A world's objects go up before its warming. Two things hold something for every object: the copies of their transforms, flags and colors, first bones and boxes (`GLObjectBuffer`), and their places in the lightmaps (`GLLightmaps`). Both follow the frame's objects through one class (`GLHeldObjects`). A world that replaces another begins both from none, and so does the stage that fills them. So a screen over a world already shown fills them the same way.

Behind the loading screen each is filled a piece at a time, a page of objects a piece (`GLHeldObjects::PIECE`), as many pieces a frame as the budget allows (the `Render/Objects` and `Render/Places` jobs). A piece is sent through the frame's ring and a copy on the GPU. A large world sent whole in one frame would look up every object there, and touch the memory of each for the first time.

Only a copy's first fill is left to pieces (`GLHeldObjects::isFirstFill`). A copy begun again is written whole in the frame that begins it, so a world that moves something fixed in every frame is whole in every frame. After the first fill, a frame writes again only the objects it changed.

- The boxes go up with the objects while the settings cull (`occlusionCulling`), so the first frame of play sends none whole.
- A world with no lightmap page places none of its objects, as no draw reads the places then.
- A mesh or a cut-out's map that goes up in play is in the shadows of the frame that puts it up (`GLAssetMirror::castersRevision()`), whatever else still waits. Under a sun, a fixed one is in every layer in that frame too, as the steps of the sun's window that it covers are drawn again ([Inside the lighting](lighting-inside.md)). Only the objects drawn with that mesh are placed in the lightmaps again.
- The first warming slice still culls and draws every caster's shadow once.

**The frame's ring** is made large enough for a frame that sends every object and every bone, before the first of them goes up (`GLBackend::makeStreamRoom`). A frame of play in which every object moves sends as much. A ring too small for it would make its buffer again in the middle of the frame, which the player sees as a hitch. A larger ring takes longer to make, so each of its three regions is made in a frame of its own, behind the loading screen and not in play. A world that outgrows the ring in play, by what it spawns, has that frame's region made half again as large as the frame needs, in that frame, and each other region in the next frame that opens it.

## What arrives in play

What arrives in play is not warmed. The frame that first shows it pays the first touch of its material and its mesh.

- A change of samples or attachments in play pays for its programs' first draws in their new state there. A pass that a setting turns on in play pays for its first use there.
- No bake in play runs a program for the first time, not even a world's first bake of a kind, nor a world's first sky, procedural or from an image. The stand-ins ran them all. A sky bake still makes the cubes it bakes into (`GLIBL::makeBack`), which a game with no sky does without.
- The first fixed caster under a sun makes the sun's layers where the world came up without them (`GLShadowAtlas::beginSunLayer`), and pays for their making and their first touch.
- With the driver's program cache cold, a start leaves the GPU idle while the programs compile, and the driver may lower its clocks. They rise again only under load, so a world that arrives then draws every pass slower until they do.

Each of these is paid once, and nothing in that frame is drawn twice.

## Key files

- `src/engine/core/frame/arrival/arrival_stages.h` - `ArrivalStages`
- `src/engine/core/frame/arrival/scene_change.h` - `SceneChange`, which makes and reads the stages
- `src/engine/core/frame/arrival/render_readiness.h` - `RenderReadiness`
- `src/backend/opengl/frame/gl_stand_ins.h` - `GLStandIns`, every program's first draw where nothing shows
- `src/backend/opengl/frame/gl_warming.h` - `GLWarming`, a world's first touch behind the loading screen
- `src/backend/opengl/storage/gl_held_objects.h` - `GLHeldObjects`, the objects' copies filled a piece at a time
