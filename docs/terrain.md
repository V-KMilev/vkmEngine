# Terrain

A terrain is ground that you shape with brushes in the editor, instead of modeling it in another program. You raise hills, paint grass and rock over them, and let plants grow where you paint. Read this page before you make an outdoor level, or before you change how the ground is built and drawn.

## The ideas

- **A terrain is an asset,** like a mesh or a sound, kept in a file of its own. It holds the heights, the paint and the plants.
- **An entity with a `Terrain`** puts the asset in the world. Where the entity stands and how it is turned places the ground. Its scale does not count.
- **The heights are a square grid.** More points to a side give finer ground and cost more.
- **The paint** mixes four layers, each a material, such as grass, sand, rock and path.
- **A plant layer** is one kind of plant, such as grass or a shrub. You paint how densely it grows, and the engine places each plant.
- **What is drawn is what is solid.** A body walks on exactly the ground that the player sees.
- **The ground can change while the game runs.** Your code can dig a crater with the same brushes the editor uses.

## Making one

In the editor, **Entity > Create > Terrain** makes a flat terrain and an entity for it, and opens the **Terrain** window. The entity has a `Terrain`, a static `Rigidbody` and a `Collider` with a `ColliderShape::Terrain` part, so things stand on it at once. The window has the brushes: raise, lower, smooth, flatten, paint, and grow plants. Each stroke is one undo step.

The ground is saved in a `.terrain` file of the project. The editor's Save writes each terrain that changed. What a game digs while you play goes away at Stop.

## The asset

`TerrainAsset` (`resource/asset/terrain_asset.h`) is a grid with `resolution` points to a side, which is always a power of two plus one. The entity is in its middle. Each square of the grid is two triangles, split the same way for `heightAt`, for the picture and for the collider.

It is cooked and loaded like every other asset ([io](io/using.md#assets)). A terrain with a fault is neither drawn nor solid, and the log says why: more plant layers than `TerrainAsset::MAX_FOLIAGE`, or heights that do not fit its grid.

**A layer looks as its material does on a mesh,** its bumps as strong too (`normalScale`). Give the four layers' materials maps of one size, 1024 or 2048 texels a side. The ground draws from arrays of its own, where the largest map of any layer sets the size of all four. Those arrays take 43 MiB of video memory at 1024 texels, 171 at 2048 and 683 at 4096, beside the maps themselves.

**The ground at a point.** `strongestLayerAt` names the layer with the largest share at a point, blended between the grid's points as the picture blends them. `terrainLayerAt` (`ecs/component/landscape/terrain.h`) asks the same of a point in the world, on the terrain of an entity. With a character's `CharacterController::groundEntity`, it says whether it stands on grass or on gravel. `Terrain::groundSounds` names what each layer sounds like underfoot ([Footsteps](audio/using.md#footsteps)).

### Changing it from code

`TerrainBrush` (`system/terrain/terrain_brush.h`) makes the changes that a stroke in the editor makes, and its `hit` finds where a ray meets the ground. Each change returns the part of the grid it touched.

Then tell the engine what changed: commit the asset with that part ([`ResourceManager::commit`](resource/using.md#using-it)), as in [this example](recipes/make-a-terrain.md#dig-a-hole-from-code). Only the ground there is made again. A commit that does not say where is correct too, but all of the terrain is read again, a little in each frame. The same happens when the list of plant layers changes.

**What code changes lasts until the scene is loaded again,** as a load reads the ground from its file. The network does not send it. So in a network game every end makes the same change itself, from something that [replicates](net/using.md#what-replicates), such as a list of the craters.

## Plants

A plant is one or more parts, each a mesh with a material, such as a trunk and its leaves.

**The engine places them.** Each square of the grid grows as many plants as the paint there asks for. Where a plant stands, how it is turned and how large it is come from the square and the layer's seed alone (`TerrainPlants::grow`). So every load and every computer in a network game grows the same plants, and a stroke changes only the plants under it.

**There is a limit on how many are drawn.** All terrains of a scene together draw at most about `TerrainPlants::MAX_PLANT_DRAWS` parts of plants. When the paint asks for more, every square on every terrain is thinned by the same share, and the log says so. A dense spot has a limit of its own: `TerrainSystem::MAX_TILE_DRAWS` for each tile, `TerrainSystem::PLANT_TILE` squares to a side.

**Distance.** A plant is drawn within its layer's `maxDistance` of the eye. It fades out as it nears that distance, so none pops as the player walks. If its meshes have [coarser levels](pipeline/importing.md#levels-of-detail), the farther plants use the first two. There are no distances to set for that.

**Shadows.** A plant casts one when both its layer and the `Terrain` cast shadows.

**While you paint,** the ground under the brush changes in the same frame, with its plants. The rest follows over the next frames, so a stroke never stops the picture. A terrain that moves takes its plants along in the same frame, and one that was hidden has them when it is shown.

## What it talks to

- **[physics](physics.md)** collides with the ground, and wakes what sleeps on ground that changed.
- **[render](render.md)** draws the ground and the plants, as it draws meshes.
- **[resource](resource.md)** holds the asset and knows which part of it changed.
- **[editor](editor.md)** has the brushes and writes the files.
- **[core](core.md)** gives the terrain its share of each frame, so building ground never makes a frame long.

## Go deeper

| To | Read |
|---|---|
| Make a level's ground, step by step | [Make a terrain](recipes/make-a-terrain.md) |
| Change how the ground and the plants are built, drawn or collided | [Inside terrain](terrain/inside.md) |
| See the fields of the component | [Components](reference/components.md#landscape) |
| Add a lake or a river | [Water](water.md) |

## Where the code is

- `src/engine/system/terrain/` holds the system: `terrain_system.h` builds the ground, `terrain_plants.h` places the plants, and `terrain_brush.h` has the edits.
- `src/engine/resource/asset/terrain_asset.h` is the asset, with `TerrainFoliage`, a plant layer.
- `src/engine/ecs/component/landscape/terrain.h` is the component.
- `src/editor/panels/terrain_editor_panel.h` is the editor's window.
