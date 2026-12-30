# Inside io

How the engine finds its own folder, opens a project's world, loads an asset and a scene, and turns components into text and back. Read it before you change a file format, a loader or what a scene keeps.

What the files promise to a game is in [Projects, scenes and files](using.md). How cooked files are made is in [Inside the pipeline](../pipeline/inside.md).

## Where the engine is

The build writes what it is into a file beside its programs, `engine.json` (`cmake/engine_json.cmake`). A build tree has one in its `bin/`, so does an SDK, and `vkm package` writes one for a game. Every path in it starts at its own folder. A program with no `engine.json` beside it stops and says so: no source path is compiled in, and no folder is guessed.

- `Roots` reads the file once (`engineRoot`, `engineCooked`, `templates`, `examples`, `vkmTool`, `serverProgram`, `packagedGame`, `gameplayModule`, `moduleStamp`). `vkm` reads the rest.
- The file's name belongs to `vkm` (`ENGINE_FILE`, `tools/vkmcli/engine.py`), because `vkm` must find an engine before it can ask one anything. The build reads the name there (`cmake/stated.cmake`) and hands it to the programs as `VKM_ENGINE_FILE`.
- `vkm` reads no `project.json` itself. It asks `vkm_cook <project> --describe`, so there is one reading of the file, the engine's.

## Opening a project's world

Every program but `vkm_cook` opens a world in the same steps. The session takes the project in one call (`Engine::open`). A program that draws loads the project's fonts. Then `SceneChange` is asked for the entry scene, and builds it under the loading screen.

- **The runtime and the server** open it through `bootPlayedWorld`, which fails when the project names no entry scene or the scene does not load. The program then stops.
- **The editor** opens it as it opens any scene (`SceneSession::openEntryScene`), so Save writes back to the file that was opened. When the entry scene does not load, a default scene stands in for it with no path, so it is never saved over the file it replaced.
- **`setProjectRoot()` comes before anything makes a path of the project.** A path made from the old root does not follow.

`vkm_cook` opens no world. It loads every scene and prefab instead ([Cooking a game](../pipeline/inside.md#cooking-a-game)).

## Loading an asset

`loadAsset` (`io/asset/asset_loader.h`) is the one way that every kind loads, in every program:

1. It finds the name's row in the table (`servingRow`). A mesh that was unwrapped for [baked light](../pipeline/inside.md#the-unwrap) has two, and the load takes the unwrapped one.
2. Where a cook is installed (`setCooker`), which is in the editor and in `vkm_cook`, a row that is missing or stale is cooked first, and so are the [levels of detail](../pipeline/inside.md#the-levels-of-detail) that a mesh lacks.
3. It reads the cooked file and adds the asset to the `ResourceManager` under the name.

What the asset names loads before it, in the same way. A mesh or a texture is an empty stand-in at once. A worker reads its file, and the result comes back to the frame through `AsyncLoadQueue`. Every other kind is read on the thread that asks.

**How a load reads is a value that the load is given,** a `Loader`. It says which manager gets the assets, whose folder is read, whether files are read now or later, whether this is the build of a world, and where failures are noted. Nothing about a load is kept anywhere else.

**Three facts have one place each in the code,** so that every load agrees on them. Only `list_files.cpp` walks a folder, sorted and without the names that JSON cannot hold. Only `rowUse` writes the use of a table's row as text, and only `useOf` reads the use of a texture that is held.

**A failure is reported once, by its cause, where the load meets it** (`Loader::reportFailure`). A failure is something a load left empty: a name that no file serves, a file that does not read, a prefab that does not open. A caller that must act on failures gives its `Loader` a list, and so sees the failures of its own load and of no other. The asset's own load says why it loaded nothing. Whatever refers to the asset, such as a component's field or a material's map, keeps the name for the next save and says nothing more. When a worker reads nothing for a mesh or a texture, that is said on the frame where the result arrives, and whoever waits for it learns of it (`awaitAsyncLoads`).

**A missing asset is said once in its manager, however often it is asked for** (`Loader::reportMissing`). The manager keeps what was asked for and did not load until it loads (`ResourceManager::noteMissing`), and counts it (`missingAssets`). Only a failure touches this, so a load that goes well costs nothing more. A host that does not cook and opens a project without an asset table says once that nothing in it loads (`loadsNothing`), with the `vkm cook` that cooks it, and no asset's load says it again. The bench fails while anything is missing ([measuring a change](../tools/testing.md#measuring-a-change)).

**A row is stale** when the files it was cooked from, as they are now, are not as that cook read them (`TableRow::read`), or when its cooked file is gone (`AssetFolder::isCurrent`). So a file that appeared or went away counts like one with other bytes. Each row is judged on its own: when an image is cooked again for one use, its other uses stay stale until each is cooked. The table also keeps a stamp of each file: its size, its time and a hash of its bytes. While the size and the time stay the same, the stamp saves reading the file again.

A cooked file that does not read costs its asset. Where a cook is installed the file is also deleted, so the next load cooks it again.

**Two processes may cook into one folder,** such as the editor and a game run from it. A cooked file is put in place whole, under a key of what it is made from, so both make the same file. Each holds its own table and writes it whole, so a save first takes the rows the other saved since, except the ones it changed itself (`AssetFolder::save`). A process holds `cooked/table.lock` while it reads and writes the table, so no save comes between. It holds it too while it puts a cooked file in place, and leaves one that the other process put there first (`AssetFolder::putCooked`), because Windows lets nobody open a file while it is replaced.

**A copy of an engine's file is made whole or not at all** (`AssetFolder::copyFileFrom`), its cooked files too. A file that holds the start of the engine's file and then nothing but zeros is what a copy that was stopped or a power cut left. It is copied again, and any other file of that name is the project's own and stays.

**The table is written as a whole, so no cook saves it.** A project's first look cooks thousands of files, and a save after each would take far longer than the cooks. So a cook leaves its rows in memory, and whoever asked for it saves them together (`AssetFolder::saveChanges`): the editor at the end of each look, and `vkm_cook` at its end. A save that fails is tried again with the next change, and once more as the project closes (`AssetFolder::save`). A program that is killed before it saves loses the rows and no cooked file, so the next cook reads those sources again and finds their cooked files made.

**What a cook could not make is remembered.** The row leaves the table, and the folder keeps how its files were for the rest of the session (`AssetFolder::fail`). It is cooked again once one of those files changes, appears or goes away (`AssetFolder::failsStill`), or at the next request when only the disk refused it. The table also keeps the name of each file whose cook left a part out (`isIncomplete`), because the rows of its other parts do not say so. The cook of a folder cooks such a file again in every run until it is whole.

**An asset keeps the key of the cooked file it was last read from or saved as** (`Resource::cooked`). When the editor looks at the project's files, it reads an asset again where its row names another key, whichever load cooked that one. For a file that is cooked alone, such as a `.material` or a `.terrain`, `Cook::keyNow` makes the key from the file as it is, without a row.

To add a kind of asset, follow [the recipe](../recipes/add-an-asset-kind.md): the kinds are the rows of `VKM_ASSET_KINDS` (`resource/asset_type.h`), and most of the rest is made from the row.

## Loading a scene

A scene loads in two halves (`SceneLoad`, `io/scene/scene_load.h`). It loads into the assets that are already there, which a change of level keeps, so what both worlds use is not read or uploaded again.

**Off the frame, a worker reads.** It reads and parses the scene's file, the prefabs that it places and those that its behaviors name. It also reads ahead the cooked files of what all of them name and the manager does not have (`WorldAssets::prefetch`), except meshes and textures, which a worker reads in any case.

**On the frame, the scene is built a step at a time** (`SceneSerializer::SceneBuild`). A step is an entity, the parts of an instance, its build, or the components of one entry. The parts of every instance are made before the first is built, because an override can name a part of a later one. `SceneChange` runs the steps as the last work of a frame under the loading screen, so they take what the rest of the frame leaves ([work ahead of need](../core/work-ahead-of-need.md)).

A name whose asset is there means that asset, and its copy on the graphics card stays.

**The assets of a prefab that a behavior's field names load with the world** (`Prefab::preload`), so that its first spawn reads no file. The prefab is built into a scene that is let go. That loads what a spawn will use, and follows the prefabs that it names in turn. A world does this once for each prefab, also where two name each other. A prefab that only code spawns loads at its first spawn, and what it names loads then.

**`build` says whether the scene came,** before anything of the old world has changed or ended. A load that fails takes back what it added.

**`finish` puts the scene in place.** First it reads again what a game changed since its file was read, such as a tinted material or a crater in a terrain (`WorldAssets::completeUsed`). So a restart starts from the files. Then it swaps the scene in, and takes out each asset that the new world does not reach (`ResourceManager::dropWorldAssets`). They are destroyed on the pool, away from the frame. Only when no worker had begun the load, and the frame's own thread read the files, does that thread destroy them too. The C library gives a block back to the heap of the thread that allocated it, so freeing them on a worker would still cost a later frame.

`SceneSerializer::load` is a `SceneLoad` finished at once.

## Putting a file in place

What the engine writes whole goes into a temporary file beside its place, which then takes the name (`WholeFileWrite::putInPlace`). So it is with JSON, terrains, cooked files, screenshots and every copy that the editor makes (`WholeFileWrite::copy`), such as those of an import.

**What a person made is then flushed to the disk** (`WholeFileWrite::flushBehind`), because the system may keep a new file in memory for long. A worker does it, as the wait can be longer than many frames.

**A file that may still be flushed is deleted with `Platform::removeFile`.** The flush holds the file open for a moment, and on Windows the standard function can leave the name in place until then.

**A program that is killed in between leaves its temporary file behind.** The editor deletes such files among the project's files and its own as it begins with a project (`WholeFileWrite::removeLeftovers`), a game those in its player's folder as it starts, and a cook those in the cooked folder. Only a name that the engine itself gives counts, and only a file last written more than two seconds before the program that cleans began. Another program may still be at work on a newer one, and a file system may count a file's time in steps of two seconds.

**On Windows a file that another program has open may refuse to be replaced.** The write then tries again until that program lets go, for as long as the longest frame that the game's clock makes up for (`Config::MAX_FRAME_ACCUMULATOR`). So a game that saves on the frame loses next to nothing of its world's time to a file that is held open for a moment. Each further file that stays held costs its world another such wait. A folder in the file's place and a file that is read-only are refused at once, and the log says which it was.

## ComponentSerializer

One pair of templates saves and loads every reflected component, with no code for any one of them. The list of components is `VKM_SCENE_COMPONENTS` (`scene_components.h`). It only declares the types, so a file that names a key compiles no component. The saving and loading code of each component is compiled once, in the file of its folder in `io/scene/rows/`, and the files that walk the list only call it. A change to one component rebuilds its folder's file, not every file that saves or loads a scene.

The templates are handed what a field may name. The `ResourceManager` turns a handle into a name and back. An `EntityNamer` and an `EntityResolver` do the same for an entity, because what an entity is called depends on the file: a scene names it by its slot, and a prefab by its place in the file. A behavior's field and an override can be read while the game's code is not built, when nobody knows their type. So an entity in them says itself that it is one (`io/scene/held_json.h`).

The keys and the enum names that a file has and this build does not read are gathered for the whole file, so that each is said once (`UnreadKeys`, `io/scene/unread_keys.h`). They are found by comparing each component and each behavior with its shape, which has every key that a save can write and the names of every enum (`ReflectJson::shapeOf`).

A field that describes one session, such as `AudioSource::playing` or whether a body sleeps, is not reflected, so it is not saved.

- **`ScriptComponent`** (`"Script"`) stores each behavior by its registered name, with its fields in `properties`. They are walked as the inspector walks them.
- **A `Collider` part** writes the fields of every shape, so changing the shape and changing it back loses nothing. The triangles of a mesh part are never written.
- **`Hierarchy`** writes only `parent`. The loader links the entities once all of them exist.

To save a component that you add to the engine, follow [its recipe](../recipes/add-a-component.md).

## What each format's version gate does

| Format | Constant | What the reader refuses |
|--------|----------|-------------------------|
| Cooked asset | `COOKER_VERSION` (`io/asset/cooked/asset_cook.h`) | anything but an exact match. It is part of each file's key, so raising it cooks every kind again. |
| Scene | `io/scene/scene_serializer.cpp` | a version that is missing, zero, or newer than this build (`readsFormatVersion`) |
| Prefab | `io/scene/prefab.cpp` | the same, and a prefab with children from before version 4 (`PARENTS_FROM_ONE_VERSION`), whose entries count their parents from 0 |
| `project.json` | `engineVersion` (`io/project/project.cpp`) | nothing. It warns, as it only says where the file came from. The editor asks, and `vkm update` moves a project. An unknown key is reported. |
| Asset table | `TABLE_VERSION` (`io/asset/asset_folder.cpp`) | anything but an exact match. The table is read as empty, so the next cook makes it again. |
| `.import`, `.material` | none | nothing. An unknown key is reported and left out. |
| `.terrain` | `TerrainFile::VERSION` (`io/asset/terrain_file.h`) | anything but an exact match. People make these files, so raising it needs a pass that writes the terrains of every project again. |
| A player's `settings.json`, `controls.json` | none | nothing. A choice that does not read is as if never made, with a warning, and the rest are taken. |
| The editor's `projects/<hash>.json`, `editor_user.json` | `FILE_VERSION`, `USER_FILE_VERSION` (`src/editor/editor_settings.cpp`) | anything but an exact match. The file is ignored with a warning. |

**Raising the version of a scene or a prefab does not stop an old file from loading.** The gate refuses files from the future, not from the past, and a field that was removed comes back at its default. An old file that would be read wrong is refused by its version instead, and the log says what to do. A prefab with children from before version 4 is one. Say in the commit what an old file will do. Change the tree's own scenes and prefabs along with the format: those of the examples, the templates and the tests. `tests/io/examples.cpp` loads each one, saves it, and fails when the two differ.
