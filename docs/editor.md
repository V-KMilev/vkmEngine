# Editor

The editor is the program you make a game in. You place things in a scene, tune them, play the game on the spot and save. Read this page before you open it for the first time, or before you change how it works.

## The ideas

- **The view** shows the scene through an eye of the editor's own. You fly it around freely, and the game's camera does not move.
- **The Hierarchy** is the window that lists the entities of the scene. Its first row, **World**, has the settings of the scene as a whole, such as the sky.
- **The Inspector** shows what you selected, one card for each component. Drag a number and the scene changes at once.
- **The Assets window** lists the project's art. You drop files on the editor to bring them in.
- **Play** runs the game on the scene as it is. **Stop** puts the scene back as Play found it, so you can try anything while the game runs.
- **Every edit of the scene or of the project's settings is one step of undo.** A drag of any length is one step. Undo takes back a saved prefab with its file. Deleting a file is no step, so Undo cannot bring it back.
- **Three things are saved apart.** The scene holds its entities. The project holds the settings of the whole game. Your own preferences follow you from project to project, and no game sees them.
- **The editor is not in your game.** It is another program that opens the same project. The game that players get holds none of it.

## How the editor works with the engine

The editor runs the same engine as the game, with the same systems in the same order. Its own system is the last of a frame: the world is drawn first, and the editor's windows are drawn over it.

While you edit, game time stands still. Play starts the clock, and your behaviors, the pieces of your gameplay code, run.

The editor builds nothing by itself. Building the code, making a project and packing a game are commands of `vkm`. The editor starts them and shows what they print in its Console. When a build is done, it loads your new code without closing.

Its source has two halves. The core holds what the editor does: the history, the sessions, the files. The UI draws it. The UI can read the world but cannot write to it. It changes the world only through the core, which makes each change a step of undo.

## What it talks to

- **[ecs](ecs.md)** holds the scene that you edit, and **[io](io.md)** loads and saves it.
- **[pipeline](pipeline.md)** cooks the art that you bring in or change on disk: it turns the files into the form a game loads.
- **[resource](resource.md)** holds the assets that the windows show.
- **[script](script.md)** gives the fields of your behaviors, and loads the code again after a build.
- **[render](render.md)** draws the view and the small pictures of assets.
- **[core](core.md)** takes a few answers from the editor each frame, such as where the view is and who has the mouse.
- **[tools](tools.md)** has the `vkm` commands that the editor runs.

## Go deeper

| To | Read |
|---|---|
| Know what Play, prefabs, the assets and the settings do for you | [Using the editor](editor/using.md) |
| Change the editor: where its code is, its state, its frame, its look | [Inside the editor](editor/inside.md) |
| Change how it opens scenes, plays the game, or undoes a step | [Worlds and undo](editor/worlds-and-undo.md) |
| Change the card of a component, the window of an asset, or the pictures | [Cards and previews](editor/cards-and-previews.md) |
| Talk to an AI agent in the editor, let one of yours work in it, or give the agents a new tool | [AI agents](editor/agents.md) |
| Make your first project in it | [Getting started](getting-started.md) |
| Show the fields of a component you add to the engine | [Add a component to the engine](recipes/add-a-component.md) |

In the editor itself, **Help > Keys & Mouse** lists the keys, and the controls have tips.

## Where the code is

- `src/editor/` holds both halves.
  - `actions`, `undo`, `session`, `input`, `view`, `agent`, `chat` and `terminal` are the core. Start with `editor_state.h` and `actions/editor_commands.h`.
  - `panels`, `overlays`, `asset_editors`, `preview`, `chrome` and `ui` are the UI. Start with `chrome/editor_system.h`, which runs a frame of it.
- `app/editor/main.cpp` is the program.
