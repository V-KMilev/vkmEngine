# Inside terrain

This page says how a terrain is built from its heights, drawn in chunks, and given its plants and its collider. Read it before you change how the ground is made.

What a game does with a terrain is on the part's page, [Terrain](../terrain.md).

## The ground

`TerrainSystem` makes each terrain's **ground** from its asset, in the Transform stage. The ground is the meshes of its chunks, its weight map and its layered material, all private assets, and the plants of its tiles. The system publishes the ground as `FrameProducts::terrain`. The ground is for the picture alone, so a server runs without the system. What moves there stands on [the collider](#the-collider), as everywhere.

A chunk is `TerrainChunks::CELLS` grid squares a side, in `TerrainChunks::LEVELS` levels. The k-th level takes every 2^k-th vertex, and the finest is nearest the eye (`TerrainChunks::levelAt`). Where two chunks of different levels meet, each hangs a skirt from the rim they share, so the gap shows ground and not sky.

A terrain with a fault has no ground and no collider, and the log says why (`findTerrainFault`). A fault is a grid that is not valid, a side of no length, or more plant layers than a terrain may have.

**A ground is made whole, then shown.** Its chunks are made in order, a few a frame, and it goes up as it is, whatever strokes land meanwhile. It is shown in the frame after the renderer holds every mesh of it and its weight map (`AssetUploads::isUploaded`). So no frame draws a chunk that is not up yet. A terrain given another grid or another asset begins another ground. Until that one shows, the terrain is drawn from the ground it had, with its plants.

`TerrainFrame::owed` counts what a terrain still owes before all of it was drawn once: its chunks, its showing and, where it has a plant layer, its tiles. All are counted from the frame it arrives in, so the count falls as they are made. It rises only when a terrain arrives, is given another grid or asset, or gets its first plant layer before it was drawn whole. The loading screen waits for it, and so do the world's first bakes. In play, the frame that shows a ground pays for its first draws ([What arrives in play](../render/arrival.md#what-arrives-in-play)).

## Following the asset

Once shown, the ground follows its asset's commits. A commit that says where it changed the asset (`Resource::changedSince`) makes a chunk due when its vertices lie there, or the ring of vertices around them that its normals read. A commit that says nothing makes every chunk due. So does a commit that changes the plant layers (`TerrainPlantLayers::key`), as a tile's paint is summed by the places of its layers. A layer replaced by one that grows and draws alike counts as the same layer, painted again, and its commit says where.

When its turn comes, a chunk is read on the frame's thread. Its weights are copied into the weight map, and the renderer writes only the chunk's texels of it. A task on the thread pool makes the rest, from a copy of the terrain around the chunk (`TerrainWindow`): its levels, where its heights differ from those drawn, and the plants of each tile that is not as asked.

**A chunk has one task at a time.** The task's result is published on the frame's thread, whole or not at all, so the plants stand on the ground that is drawn. A chunk whose asset changes meanwhile is drawn as its task made it, then made again. A task keeps the plant layers it began with. Where the layers changed meanwhile, the levels and their plants still land together, and the plants are grown again after.

The chunk under the center of the newest commit, where the commit names one, is made on the frame's thread in that frame, and any task it had is dropped. The other chunks go after those due before them, the nearest to the center of their region first.

## Plants

Plants grow a tile at a time, `TerrainSystem::PLANT_TILE` squares a side. A tile grows a share of what its paint asks for, so that the plants of every shown terrain together stay within `TerrainPlants::MAX_PLANT_DRAWS` (`TerrainPlants::shareOf`).

When that share changes, or what the layers grow or draw, every chunk's tiles are looked at in turn. A task of its chunk grows each tile again that is not as asked. Until every tile has had its turn, tiles grown at an older share may hold more plants than their share now.

A tile that would take the plants past twice `MAX_PLANT_DRAWS` waits until others are thinned. Meanwhile it keeps its plants, unless the ground moved under them. Then it is bare, rather than draw plants off the ground.

## What a frame spends on it

The system's lane has three jobs, in this order: the pages of the plants' space, the chunks and the tiles ([Work ahead of need](../core/work-ahead-of-need.md)). They take what the frame's budget allows, in play, in the editor's still world and under the cover alike.

A piece is the frame thread's part of the work: a page made, a chunk read and its task begun, tiles looked at until one needs a task, or a result published. A result is counted in the plants it lists, and holds one chunk's tiles at the most (`TerrainSystem::MAX_TILE_DRAWS` each). The levels and the plants themselves are made on the thread pool.

**Under the cover the pool never runs dry.** There a job begins all the tasks that its frame has time for. In play it has as many under way as the pool has workers, which leaves the workers free for the rest of the frame.

Each job has its own room on the pool, so the chunks begun under strokes in every frame never hold back the plants. The terrains take turns: each job goes on from the terrain after the one it served last. So strokes in every frame hold back neither another terrain nor the rest of their own. The chunk under each terrain's stroke is made in the frame of the stroke, past the budget.

## In the cull

`VisibilitySystem` lists the plants first, then the chunks, both as fixed objects, and then the meshes ([What a frame draws](../render/visibility.md)). So a mesh that is spawned or removed moves no plant's index.

A tile's plants are a group (`TerrainPlantGroup`): a run of `TerrainFrame::plants`, in the terrain's own space. The cull writes again only the groups whose revision moved. Each group names its terrain's `TerrainPlacement`, which says where the terrain lies this frame and whether it shows. So a terrain that is moved or hidden lists no plant again, and the cull places a moved terrain's plants again in that frame.

The cull tests a group's box before its plants, a group at a time, in parallel. A group wholly in view, and too near for any plant of it to fade, is taken without testing its plants. A tile's plants pick their levels together, and new levels fade in over the old. Each plant fades out by itself as it nears its layer's reach ([what fades](../render/visibility.md#the-cull)).

**The plants' space.** `TerrainPlantSpace` hands out the runs. A run is a power of two of slots, at a multiple of its size. It is less than twice a tile's draws when it is given, and kept until it is more than four times them (`ROOM_SLACK`). So a tile that is thinned and thickened again keeps its run.

While a terrain has a plant layer, the space holds one page at the least, and as many as all the terrains' plants ask for (`TerrainPlantSpace::expect`): it doubles until twice their draws fit, as a run is under twice its draws when given. The pages are made ahead, before a tile is grown, and the space takes their length at once. So the meshes' indices, which follow the plants', move once as a terrain arrives, and again only when paint doubles the space, while a world with few plants holds little. That length is no bound. Tiles grown at older shares, runs kept while their plants thin, and the gaps between runs may ask for more. A tile that finds no run free is drawn as it was until one more page is made, the next frame in play. The pages are given back once no terrain has a plant layer. Nothing listed is copied as it grows (`PagedArray`).

## The collider

The collider is vkmPhysics' `HeightGrid` over the terrain's heights alone, kept in the scene's `CollisionMeshes`. It is built on the frame from a copy of the heights, when the terrain arrives or is given another grid. From then on it is written where the commits say the heights changed, or whole where they say nothing. So a tick never waits for ground that a tick committed. What sleeps on heights that moved is woken ([Inside physics](../physics/inside.md#waking-what-lost-its-support)).

## The file

A `.terrain` file holds a `TerrainFile` (`io/asset/terrain_file.h`). The editor writes each changed terrain at a save (`writeTerrainFiles`), and the next load cooks it again.

## Key files

- `src/engine/system/terrain/terrain_system.{h,cpp}` - `TerrainSystem`
- `src/engine/system/terrain/terrain_chunks.{h,cpp}` - chunks, levels, skirts
- `src/engine/system/terrain/terrain_plants.{h,cpp}` - where plants stand
- `src/engine/system/terrain/terrain_plant_layers.{h,cpp}` - what they are drawn as
- `src/engine/system/terrain/terrain_plant_space.{h,cpp}` - the slots they are listed in
- `src/engine/system/terrain/terrain_window.{h,cpp}` - `TerrainWindow`, the copy a task reads
- `src/engine/core/frame/terrain_frame.h` - `TerrainFrame`, what is published
- `src/engine/io/asset/terrain_file.{h,cpp}` - the `.terrain` body
- `src/editor/panels/terrain_editor_panel.{h,cpp}` - the Terrain window
- `src/editor/session/asset/terrain_files.{h,cpp}` - the terrains' files, written at a save, and their copies against a crash
- `src/editor/terrain_tool.{h,cpp}`, `src/editor/overlays/terrain_tool_overlay.{h,cpp}` - the brush
