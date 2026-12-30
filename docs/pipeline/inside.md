# Inside the pipeline

This page says how the cook turns source art into cooked files, how it knows that one is still good, and how it cooks a whole game. Read it before you change an importer, add a format, or change anything that the cook writes.

What a game maker does with art is in [Importing art](importing.md). How a cooked file is found and loaded is in [Inside io](../io/inside.md#loading-an-asset).

## The folders of the pipeline

The importers and the cook live in `src/pipeline/`, outside the engine. Only the editor and `vkm_cook` link them, so a shipped game carries no importer.

- `import/` turns the bytes of a source file into assets. `loadSourceModel` reads a model of any format into one set of terms, `SourceModel`, and `model_import.cpp` builds the parts from it. So what happens after the parse is written once for every format.
- `cook/` calls the importers and writes the cooked files. It also has the bakes of a texture and a font. The editor calls an importer too, to place or move a model and to make a material from a folder.
- `mesh/` holds what the cook and the editor share: levels of detail, decimation and the lightmap unwrap.

The engine makes no shapes in code: those of a game are files of its project. A mesh that code builds, such as a chunk of a terrain, names no file, so it is never cooked and never loaded back.

## The cook

The cook (`Cook`, `pipeline/cook/cook.h`) is the only code that reads source art. It is given a name, its kind and its use, and it writes cooked files and rows of the table. `cookAsset` is what a load calls for a missing or stale row, and for every mesh ([its levels](#the-levels-of-detail)), where a host installed it (`setCooker`).

- **A model file is cooked whole, in one parse:** every part but its images, and each level that its `.import` asks for.
- **An image is cooked once for each use** that it is asked under. A mesh has one use beside the plain one, for [baked light](#the-unwrap).
- **Any thread may cook.** One source file is cooked by one thread at a time, and a thread that waited for another finds the row already made. The pictures inside one model are cooked beside each other, as files of their own are. Two names of the same bytes share a cooked file, which is written once. The editor's cook has a thread of its own and is no task of the pool, because the work of a pool task cannot spread over the pool.
- **An exception in a cook is a failure of that cook,** so whoever asked for it gets an answer.
- **A cook that failed is not run again** until a file that it read changes, whoever asks ([io](../io/inside.md#loading-an-asset)). Only when the disk refused a cooked file does the next request cook again.

**A cooked file is named by what it is made from,** so what did not change keeps its file, and is not cooked again. The key is a hash of `COOKER_VERSION`, the kind, the use and that source (`cookedKey`):

| Of | The source |
|---|---|
| A sound, a font, a `.material`, a `.terrain`, an image | The bytes of its file. For an image those of its `.import` and of the normal map it is paired with too, and an image inside a model counts by its own bytes. |
| A mesh, a material, the rig or a clip of a model | A parse gives them all at once, so each is made, and its key is the hash of the file made. |
| A mesh with lightmap coordinates | The cooked file of the plain mesh, and the mesh's name |
| A level of detail | The cooked file of the mesh that it is made from, and the share of the triangles |

So a new export of a model makes its parts from the parse, which is quick, and finds that most of them are the files it has. Only a mesh that changed is unwrapped or thinned out again, and only an image that changed is compressed again. Two images of the same bytes share one cooked file.

**A row never stands for bytes that its file was not made from.** Each file is stamped before it is read, and the parse of a model says which files it read, with their stamps (`ModelParse::files`). A cooked file gets its name only while those files are still as they were stamped. When one was saved meanwhile, the cook fails, and the next request cooks again.

**A row lists the files that its cook read or looked for, and no others,** with one hash of their bytes (`TableRow::read`). A model's `.import` is an input of its levels and its clips, which read it, and of no other part. So a marker that moves cooks the clips again, and no mesh.

**A row is current** while its files still give that hash and its cooked file can be read (`AssetFolder::isCurrent`). A row that is not leads to a cook, which may find the cooked file made and only write the row again.

**Every name is UTF-8,** because the table, the scenes and the settings are JSON, which holds no other text. A file or a folder with any other name is no asset (`AssetName::kindOf`). A walk over a folder leaves it out and says to rename it (`listFiles`), an import refuses it, and a model that reads such a file beside it does not load.

**Raise `COOKER_VERSION` whenever anything that the cook writes changes.** A test fails when the bytes of any kind change under the same version.

**A cook gives the same bytes on every platform.** For that, the trigonometry and the sort of the unwrap, and the power function of an sRGB mip, are the engine's own (`src/pipeline/portable_math.h`), and so is the order in which a font's glyphs are packed. MikkTSpace and ufbx still use the C library's functions, so what they make may differ in a last bit.

The layouts of the cooked files (`.vkmc`) are in `asset_cook.cpp`. The writer and the reader hold each kind to the rules stated beside its asset, so nothing cooks that will not read.

## The bake of a texture

`bakeTexture` (`src/pipeline/cook/texture/texture_bake.h`) makes every mip level from the one above it, in linear floats, and rounds only what it stores. What the texels mean decides how they are filtered:

- **A color** is filtered as linear light and weighted by its alpha.
- **A cut-out** keeps the share of its texels that pass the alpha test in every level, so that leaves do not thin out.
- **A normal map** is filtered as a direction.
- **A metallic-roughness map,** and the combined one with occlusion, gets rougher in each level, for the bumps of its normal map that the level can no longer show (Toksvig).
- **Half floats** are averaged, because a sharper filter makes negative values around bright light.

R8 is stored as BC4, RG8 as BC5, and the 8-bit colors as BC7. A table (`TextureUsage::Table`) is never compressed.

## The levels of detail

`makeLevels` (`src/pipeline/mesh/lod_generator.h`) makes every level of a mesh from the full one, with the shares that the model's `.import` lists. The simplifier says how far a level lies from the full mesh, in meters. The cook writes into the level from which distance that is one pixel (`MeshAsset::drawnFrom`).

**A loaded mesh knows its levels** (`MeshAsset::levels`), and no file says which they are. The loader finds them by name when the mesh is asked for, and again when it has been read, because that read may have cooked them (`loadLevels`).

**The row of a full mesh does not say which levels are listed,** because the `.import` is no input of it. A new number of levels must not unwrap the mesh again. So where a cook is installed, each load of a mesh asks it, and it compares the list with the rows of the levels.

**The editor makes no level itself.** The Mesh card writes the `.import` and loads the levels by name (`setLevelCount`), so a worker makes them and no frame waits.

## The unwrap

The lightmap coordinates of a mesh are cooked for a use of its own, `lightmap` (`LIGHTMAP_USE`), beside the plain mesh and not instead of it. An import does not wait for them, and a mesh that only movable entities draw never gets them.

- **The world says which meshes** (`meshesToUnwrap`): those of its fixed entities and of its terrains' plants that are opaque and have no coordinates yet.
- **`cookUnwrapped` makes them** from the plain cooked mesh, without a parse of the model. It also makes the levels of the mesh again, so that they read the same lightmap. It holds no lock that another cook or a load of the mesh needs. A level that is asked for later is made from the unwrapped mesh too, by the cook of the model.
- **A large mesh is cut into compact pieces** of `PIECE_TRIANGLES`, and no chart crosses from one to the next. The time that xatlas takes grows with the square of the triangles it makes charts of at once, and it can only be ended between two pieces.
- **A load takes the unwrapped mesh where it is current,** and the plain one otherwise (`servingRow`). Nothing has to ask for it. When the plain mesh changes, its unwrapped row goes with it.
- **The editor** unwraps on a thread beside its cook. It ends after the piece in hand when the world no longer wants the mesh, or when a new export changed it. An export that left the mesh as it was does not end it. Once the row is there, the editor reads the mesh again as it does any changed asset, but does not say that a file changed.
- **`vkm_cook`** unwraps after each world that it loads, one mesh on each worker. A package carries one cooked file of a mesh: the unwrapped one where a world wants it.

`MeshAsset::lightmapSide` is the side of the lightmap that the charts were packed for. A mesh of many charts needs a larger one, and a smaller lightmap would let them run into each other.

## Cooking a game

`vkm_cook` opens no world to play. `cookGame` (`src/pipeline/cook/game_cook.h`) loads every scene and every prefab as a game loads it, and then what `project.json` names: the fonts, the splash's logos, the loading pictures and the grading strip. Each asset cooks as it loads.

Each load notes what it left empty (`Loader::notingFailures`). The cook fails when anything was, because a package of that world would ship the gap. It fails too when a file that a world uses is saved while the world cooks, because the package would leave that asset out. It still goes on to the next world first, so one run names every failure. A cook that failed writes no list for the package and deletes nothing.

A cook that succeeded writes that list, `cooked/package.json` (`package_list.h`), and deletes the cooked files that no row of the table names. It keeps those that a row another process saved names, and those written since the table was last saved, which another process may be about to name. `vkm_cook --engine` does the same for the engine's own folder, and the build runs it.

## Key files

[Pipeline](../pipeline.md#where-the-code-is) names the folders and the headers to start with. Beside them:

- `src/pipeline/cook/game_cook.h`, `package_list.h` - a whole game, and what a package carries
- `src/pipeline/import/model/source_model.h`, `model_import.h` - a model
- `src/pipeline/cook/texture/texture_bake.h`, `font/font_bake.h` - the bakes
- `src/pipeline/mesh/lod_generator.h`, `mesh_decimate.h`, `lightmap_unwrap.h` - the work on meshes
- `src/engine/io/asset/cooked/asset_cook.h` - the cooked format
- `src/editor/session/asset/editor_cook.h`, `asset_files.h` - the editor's cook, its moves and deletes
