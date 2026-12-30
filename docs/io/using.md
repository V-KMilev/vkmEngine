# Projects, scenes and files

What the files of a project hold, where a game and its player keep theirs, and what a load or a save promises. Read it when you write a project's files by hand, save a player's progress, or wonder what happened to a file that did not read.

The assets in memory are in [Assets in a game](../resource/using.md). How a load works inside is in [Inside io](inside.md).

## A project

A directory is a project when it holds a `project.json`. `Project` (`src/engine/io/project/project.h`) is all that this file says, from the game's name and its first scene to its `render` settings. [The project's settings](../reference/settings.md#the-projects) lists them, and [Listing actions](../input.md#listing-actions) says how an action is written. They say what the game looks like for everyone. What a player chooses is kept apart, in the player's own folder ([Render settings](../render/using.md#render-settings)).

- **The tick rate is the project's,** because both ends of a networked game must tick alike.
- **The icon** is a PNG of at most `Project::MAX_ICON_SIDE` pixels a side, the largest that a Windows program can have.
- **A key that is missing keeps its default.** So does a key that does not read, and the log says so.
- **A key that the engine does not know is named in the log,** as a mistyped one would otherwise leave its setting at the default in silence.
- **A save changes only what you changed.** All else stays as you wrote it, also a key that the engine does not know and a value that does not read. A list or an action that you edited is written whole.
- **A `project.json` that does not parse stops every program.** Only the editor, from its start screen or its menu, still opens the project, with the defaults, and does not write over the file.

### Who owns a path

Every file belongs to the engine, to the project or to the player. `Roots` (`src/engine/io/project/roots.h`) has a root for each. To tell a project's file from a person's, ask: would you commit this?

| Root | Owns |
|------|------|
| `engineRoot()` | what ships with the engine, which a game only reads |
| `projectRoot()` | the game being made: its content, its code, and what the cook makes of its files |
| `playerRoot(game)` | what a game writes for its player, such as settings and saves. It is a folder named after the game, or as its `playerFolder` says (`Project::playerFolderOrName`), where the system keeps a user's settings. The folder's name leaves out what a file's name cannot hold (`fileNameOf()`). |

- **No path depends on the working directory.** A project's paths start at its root.
- **The folders of a project are one list** (`VKM_PROJECT_FOLDERS`): `assets`, `scenes`, `prefabs` and `src`, and what the tools make: `build`, `bin`, `cooked`, `logs` and `dist`.
- **Nothing missing is replaced in silence.** Art or a font that is named and not there is reported, and the game goes without it: text in a missing font draws nothing. Only the icon is replaced by the engine's, with a warning.
- **Logs go to the project's `logs/`.** A packaged game writes nothing into its own folder, so its logs go to the system's folder for such state, under the name of the player's folder. Each log opens with the versions of the game, the engine and its libraries.

The editor keeps its own files in a folder of its own, never in the project: your preferences, the window layout, its state for each project, and the copies it makes against a crash.

What each program does when a project is broken or misses a part is on [their page](../app.md#when-a-project-will-not-open).

## A game's own files

A game also has files of its own: its settings, a player's profile, a save. Put what you want to keep in a struct with a reflect block.

- `playerFile(name)`, in a behavior, gives the path of a file in the player's folder.
- `writeOwnFile(path, record)` writes the struct by its field names, whole or not at all, and `readOwnFile<T>(path)` reads it back (`src/engine/io/json/own_file.h`).
- **A save is there when the call returns.** A worker then flushes it to the disk, which can take longer than many frames. From then on a power cut leaves it whole.
- **A read never fails.** A field that the file lacks keeps its default, so an older save still loads. A field that does not read keeps it too, and so does every field of a file that is missing or damaged. A damaged file is renamed first, `progress.json` to `progress.json.damaged`, so the next write does not wipe what it held. The log says what it could not read.
- Without the struct, the same two calls write and read the JSON itself, and `ReflectJson` (`src/engine/io/json/reflect_json.h`) turns a struct into JSON and back.

[Save a player's progress](../recipes/saves-and-settings.md#save-a-players-progress) has the few lines.

## Scene files

`SceneSerializer::save` writes a `version`, the `entities`, and the scene's `environment` and `physics`. Each entity is one record. Its `id` is the entity's slot, and each of its components stands under a short name. A component names an asset by the asset's name, and a load brings in every asset that it meets. It names another entity by that one's `id`, which a behavior writes as `{"entity": 88}`, so that a load knows it for an entity even while the game's code is not built.

- **A load that fails changes nothing.** The scene is built aside, and takes the old one's place only when the whole file was read. The world that asked for it plays on, with everything the game changed, and the log says why. The game in that world does not get the scene read again, however often it asks. A file that you mended is read in the next world, or when the editor opens it. A load with an empty name, as from a scene field that nobody set, fails in the same way.
- **A field of the wrong type fails the load,** and the log names the entity, the component and the type that was expected. Two cases only warn. A behavior's field keeps its value, and an enum name that this build lacks gives the default. The log says such a name once for the file, with its field and the first entity that has it, and the next save writes the default over it.
- **A missing asset or prefab costs only itself,** and is reported.
- **A name that found nothing is kept.** The field keeps the name while its handle is empty (`AssetRef::missingName`), and a save writes it back. So you can open a scene whose art is missing, save it, and lose nothing.
- **A key that this build does not know is reported once,** and the next save leaves it out. A behavior that the game's module does not have is reported once too, but a save keeps it.
- **A crash of the program never leaves half a file.** Every JSON file is written whole to a temporary file, which then takes the old one's name (`WholeFileWrite`). What a person made, such as a scene, a prefab, a material or a game's own file, is then flushed to the disk by a worker, so a power cut a moment later leaves it whole. What a cook makes is not, because it can be made again.

## Prefabs

A prefab is one entity and everything under it, saved in a file of its own under `prefabs/`. Its components name their own assets, so it can be placed in any scene.

The file is like a scene's, but it holds only the `version`, the `entities` and `nextUid`, the next `uid` to give out. The first entity is the root. Each one after it has a `uid`, its number for good, and a `parent`, where a scene has the `id` and the `Hierarchy`. A `parent` is the place of an earlier entity in the list, counted from 1. A component or a behavior that names another entity does it by that place too. The log says a place that the file does not have, and what named it then names nothing.

A scene does not store the entities of an instance. It stores a `PrefabInstance`: the file's path, where the root stands, and what is different about this one. So a change to the prefab reaches every instance the next time a scene loads, and in the editor's open scene as soon as you apply it. Each entity of an instance keeps its slot, so a reference to one still finds it. A prefab inside a prefab is refused.

### Per-instance overrides

Three things can differ from instance to instance: the `Transform` of the root, the overrides, and the entities that were added. An override is one field of one component of one entity in the prefab, found by the entity's `uid`, 0 for the root.

- **An override is stored when you make it.** It is never worked out by comparing an instance with its file, because that would turn a load's failures into overrides.
- **An override whose target is gone,** or whose value the field cannot hold, is kept, reported once, and not applied. **Revert All** in the editor takes it out.
- **An override names an entity as `{"entity": 88}`,** also in a field of a component, whose own record has the plain number.
- **A behavior's field is named with its behavior:** `"Script": {"Lever.opens": {"entity": 88}, "Lever.seconds": 2.5}`. A struct or a list is one field. The second `Lever` of an entity is `Lever#2`. So behaviors of one type go by their order: when the prefab loses the first, the next one gets the first one's overrides. The same happens to what you change on the second while the first is removed from an instance, because a load brings the removed one back.
- **What was added is an entity of the scene like any other,** whose parent is a part of the instance. When the prefab no longer has that part, the entity goes under the instance's root, and the log says so. In the open scene it stays where it stood. A scene's file does not say where the part stood, so after a load the entity's `Transform` counts from the root.

## Assets

An asset is named by its file. Where the file comes from, what its settings are and what ships is in [Importing art](../pipeline/importing.md).

### Names

A name is the file's path from the project's root, with `/` on every platform. When a file holds many assets, `:` and the part follow: `assets/rock.png`, `assets/crate.glb:mesh0`, `assets/crate.glb:mesh0:lod1` (`io/asset/asset_names.h`).

- **The kind is read from the name:** a model file with its part, an image, a sound, a font, a `.material` or a `.terrain`. A model file without a part names no asset.
- **The parts of a model** are `mesh<i>`, `mat<i>`, `skeleton`, `clip<i>` and `img<i>` ([Importing a model](../pipeline/importing.md#importing-a-model)). A mesh part followed by `lod<n>` is one of its coarser levels.
- **A name with no file loads nothing.** A mesh that a game builds as it runs lives only as long as the game runs.
