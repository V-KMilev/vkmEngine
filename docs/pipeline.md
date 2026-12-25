# Pipeline

Art programs write files that are good to edit but slow to load. The pipeline turns them into files that a game loads fast. Read this page before you bring art into a project, or before you change how art is read.

## The ideas

- **Source art** is the file that an art program writes: a model, an image, a sound or a font. It lives in the project's `assets/` folder, and you keep it in version control.
- **A cooked file** holds the same content in the form that the engine loads. It is made from the source art and can always be made again, so version control ignores it.
- **The cook** is the code that makes cooked files. It is the only code that reads source art.
- **The table** lists each asset by its name, with the cooked file that holds it. A running game finds every asset through the table.
- **A part** is one of the assets inside a model file. One file can hold meshes, materials, a skeleton, clips and images, and each has a name of its own, such as `assets/crate.glb:mesh0`.
- **Import settings** say how a file is read when the usual way is not right for it. They are in a small file beside the art, `<file>.import`.
- **A level of detail** is a coarser copy of a mesh for when it is far away. The cook makes the levels that you ask for.
- **A package** is what you give to players. It carries cooked files, and no source art but the icon.

## From a file to the screen

1. You put a file into `assets/`, or drop it on the editor's window, which copies it there.
2. The cook reads the file and its settings. It compresses images, builds the lists of triangles, and bakes fonts.
3. It writes the results into the project's `cooked/` folder and adds them to the table.
4. A load asks for an asset by name, finds it in the table and reads the cooked file.

You seldom start the cook yourself. The editor cooks a new file soon after it is in `assets/`, and an image when something first uses it. When a loaded file changes on disk, the editor cooks it again. `vkm run` and `vkm package` cook before they go on. A file that has not changed is never cooked twice.

The game that players run cannot cook. It has neither the art nor the code to read it.

## What it talks to

- **[io](io.md)** looks assets up in the table and reads the cooked files. It also defines their format, which the cook writes.
- **[resource](resource.md)** defines what each kind of asset holds.
- **[editor](editor.md)** runs the cook on a thread of its own while you work.
- **[app](app.md)** has `vkm_cook`, the program that cooks a whole project.
- **[tools](tools.md)** has `vkm run` and `vkm package`, which run that program.

## Go deeper

| To | Read |
|---|---|
| Bring in a model, an image or a sound, set how it is read, and see what ships | [Importing art](pipeline/importing.md) |
| Add a format, change what the cook writes, or learn when it cooks again | [Inside the pipeline](pipeline/inside.md) |
| Import a character and make it walk | [Add a character](recipes/add-a-character.md) |
| Give the game to players | [Ship a game](recipes/ship-a-game.md) |
| Add a kind of asset to the engine | [Add an asset kind](recipes/add-an-asset-kind.md) |

## Where the code is

- `src/pipeline/` holds the cook. In it, `import` reads source files, `cook` writes cooked files, and `mesh` makes levels of detail and lightmap coordinates. `cook/texture` compresses images, and `cook/font` bakes fonts. Start with `cook/cook.h`, and with `cook/import_settings.h` for what a `.import` holds. Only the editor and `vkm_cook` link this code.
- `src/engine/io/asset/asset_names.h` has the file endings that are read, and the names of a model's parts.
- `src/image/` decodes the few images that a program reads by path and not as an asset, such as the icon of its window.
- `assets/` holds the engine's own art: the basic shapes, the default material, the fonts and the logo. The engine's build cooks it.
