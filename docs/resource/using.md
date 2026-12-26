# Assets in a game

This page is for code that works with meshes, textures or materials itself, and not only through a scene. It says how to find an asset, make one, change it and keep hold of it, and what each kind holds.

An asset's file, its settings and its name are in [Importing art](../pipeline/importing.md). A scene brings the assets it names by itself, so many games need nothing here.

## Using it

`ResourceManager` (`resource/resource_manager.h`) owns every asset that is loaded. A behavior reaches it with `resources()`:

```cpp
ResourceManager& rm = resources();

MeshHandle named = rm.add(MeshAsset{ ... }, "wall_512");      // the name is its identity
MaterialHandle red = rm.findOrAdd<MaterialAsset>("game:red", makeRed);   // made once

const MeshAsset& mesh = rm.get(named);   // read
MeshAsset& mut = rm.edit(named);         // write...
mut.vertices.push_back(...);
rm.commit(named);                        // ...then tell the renderer

MeshHandle byName = rm.findByName<MeshAsset>("wall_512");
rm.remove(named);
```

A field that points at an asset is an `AssetRef<Asset>` (`resource/asset_ref.h`). It is used as the handle it holds. While no asset has the name that the file gave, it keeps that name, and a save writes the name back. A handle that your code gives it takes the place of that name. A material's maps, a terrain's layers, and the mesh and material of each part of its plants are `AssetRef`s too.

- **A handle holds a slot's index and generation.** So a handle to a removed asset can be detected, but using it is still an error. For a handle that you did not just make, ask `isAlive(handle)` first, or use `tryGet` and `tryEdit`, which give null. A handle is good for one session only, which is why files store names.
- **One name is one asset.** `add(asset, name)` with a name that exists replaces that asset's contents and keeps its handle. So adding by name can be repeated, as happens when a script reload starts the behaviors again. `findOrAdd` leaves an asset that exists as it is.
- **A skeleton and a clip change only as a whole**, through `add` or `swapValue`, which check them. `edit` of one does not compile.
- **`addPrivate()` makes a hidden asset.** The pickers and the Assets window do not show it, and no scene saves it.

## The kinds

The fields are in each kind's header under `resource/asset/`. Four kinds are explained with the part that uses them: a [font](../ui/using.md#fonts), a [clip](../animation/using.md), a [sound](../audio/using.md#the-clip) and a [terrain](../terrain.md#the-asset).

**`MeshAsset`** holds vertices, indices and bounds, and two streams that may be empty. `skin` gives each vertex its four bone weights. `lightmapUVs` is a second set of texture coordinates that a baked lightmap is read with, and the cook makes it for the meshes that [baked light falls on](../pipeline/importing.md#lightmap-coordinates). Code that fills `vertices` must call `computeAndSetBounds()`. Code that fills `skin` must call `computeAndSetSkinRadius(skeleton)`: with the radius left at zero, a character disappears while part of it is still in view. `findMeshFault` says what a mesh must hold to be drawn.

**`TextureAsset`** holds the texels of every mip level, and `TextureParams`. A texture is filtered smoothly (trilinear) unless its `.import` asks for `nearest`, for pixel art and lookup tables:

```json
{ "wrap": "clamp", "filter": "nearest" }
```

While a game runs, a texture that was read from its file gives up its texels once the renderer has its own copy. From then on `pixelData` is empty, while the texture still draws and its `params` stay. On a server, which draws nothing, `pixelData` is empty from the start. A texture that your code makes, or commits a change to, keeps its texels, so you can write to it again as the game plays. The editor keeps the texels of every texture.

**`MaterialAsset`** holds a type, a set of values, and a texture for each map. The type is `Opaque`, `AlphaMask` (a cut-out), `Transparent` or `Unlit`. Glass is `Transparent` with a `transmission` of 1. An `Opaque` or `AlphaMask` one with a `transmission` lets light shine through from behind, but shows nothing that is behind it.

- **Where the maps are read:** at `uv * uvScale + uvOffset`. With `boxMapping` set, the `uv` comes off the object's own box instead, at that many meters a repeat, so a cube stretched into a beam keeps its texture square. On a mesh that never moves (`movable` off) the count starts at the world's origin, so two walls that meet carry one row of bricks on; on one that moves, at its own. A skinned mesh and water ignore `boxMapping`. A decal ignores all three, because its image fills its box.
- **What the values mean** is what glTF says of the same names. `emission` is a linear color.
- **A layered material** blends up to four others by a weight map. A terrain makes one to draw its ground with. It is never saved.

**`SkeletonAsset`** holds a flat array of bones, each with a name and its parent's index. A parent always comes before its children, so one loop can pose the rig, and a bone cannot be its own ancestor. Code finds a bone by name with `indexOf`.

### How an image is read

An image file does not say what its numbers mean. The place that uses the image says it:

- **A material's slot** says it. Albedo and emission are color, the normal map is a normal, and every other map is data. The albedo of a cut-out also keeps its coverage across the mip levels, so leaves do not thin out with distance.
- **A component's field** reads color, unless its kind says otherwise (`io/asset/texture_uses.h`).
- **The grading strip** of the render settings is a table. Its texels are kept as they are, with no mip levels.
- **One image read in two ways is two textures**, each cooked in its own way.

The cook makes the whole mip chain. It filters color, normals and roughness each in its own way, so that they still look right from far away. It compresses the levels in blocks where the content allows, so the running game only uploads them. Data wider than a byte, such as a 16-bit PNG or the light of an HDR image, keeps its precision as half floats.
