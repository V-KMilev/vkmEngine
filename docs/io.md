# Io

Everything that lives on disk passes through this part: the project, its scenes, its prefabs, its assets and a player's own files. Read this page to learn what a project is made of, or before you change how something is saved.

## The ideas

- **A project** is a folder with a `project.json`, which says the game's name, its first scene, its controls and how it draws. The folder holds the game's scenes, art and code too.
- **A scene file** lists the entities of one world and the components of each. It is text (JSON), so you can read it and compare two versions.
- **A prefab** is one entity with everything under it, saved in a file of its own. You place it many times, and a change to the file reaches every copy.
- **A name** says which asset a field means: the path of its file in the project, and for an asset inside a model also its part. Files store names, so a scene works on every computer.
- **A reflect block** lists the fields of a struct once. Saving, loading and the editor's inspector all read that list, so a new field needs no code for any of them.
- **A root** is where a path starts. The engine's files, the project's and the player's each have their own, and nothing depends on where a program was started.
- **The player's files** are a game's settings and saves. They lie in the player's own folder on their computer, never in the game's. A save is a struct with a reflect block, read and written whole by one call.

## What a load and a save promise

A load that fails changes nothing: the world that was open stays. A missing image or sound costs only itself. The log says so, and the scene keeps the name, so saving does not lose it. A save writes the whole file or leaves the old one, also when the program crashes in the middle.

A scene loads beside the game. Worker threads read its files, and the frame builds it a little at a time under the loading screen. It takes the place of the old world only when it is whole.

## What it talks to

- **[ecs](ecs.md)** holds the scene that a file fills.
- **[resource](resource.md)** holds the assets that a load brings in.
- **[pipeline](pipeline.md)** cooks the art into the files that a load reads.
- **[script](script.md)** gives each behavior's fields to save and to load.
- **[core](core.md)** asks for the next scene and shows how far it has come.
- **[editor](editor.md)** saves what you make, and **[app](app.md)** opens a project for each program.

## Go deeper

| To | Read |
|---|---|
| Know what a project, a scene and a prefab hold, and what a name is | [Projects, scenes and files](io/using.md) |
| Save a player's progress | [A game's own files](io/using.md#a-games-own-files) |
| Change how files are found, read or built into a scene | [Inside io](io/inside.md) |
| See every key of a project's and a scene's settings | [Settings](reference/settings.md) |
| Know what each program does when a project will not open | [App](app.md) |
| Make a component that you add to the engine survive a save | [Add a component to the engine](recipes/add-a-component.md) |

## Where the code is

- `src/engine/io/` holds all of it:
  - `project` has `project.h`, and `roots.h`, which knows where everything is.
  - `scene` reads and writes scenes and prefabs. Start with `scene_serializer.h`.
  - `asset` finds an asset by its name and loads it. Start with `asset_loader.h`.
  - `json` turns a struct into text and back, in `reflect_json.h`.
- `src/engine/base/reflect/reflect.h` has the macros of a reflect block, and `Reflect::same` and `Reflect::copyFields`, which compare and copy the fields that a block lists.
