# The programs

The engine comes as four programs. One makes a game, one plays it, one hosts it for several players, and one prepares its art. None of them holds a game of its own: each opens a project, the folder with your scenes, art and code. Read this page to learn which program does what, or when one will not start.

## The ideas

- **A program opens a project.** The same program plays every game, and the project is what makes it yours.
- **Which program you start says what happens.** Its arguments only say how.
- **The main loop** (`Engine`) is the same in the three programs that run a world. Each gives it the engine's systems, the server without those that only make the picture. The editor adds its own windows.
- **The gameplay module** is the library that your game's code is built into. A program loads it when it opens the project, so none has your code inside.
- **A file beside the program** says where the engine's own folder is. It is called `engine.json`, and the build or the package writes it. A program that finds none stops and says so.
- **An argument that a program does not know stops it**, and it says how it is used. So a mistyped `--connect` never becomes a game for one player.
- **A packaged game** is the player program under your game's name. Its project comes with it, so a player starts it without an argument.

## The four programs

You rarely start them by hand. [`vkm`](tools.md#the-command) builds the project first and then starts the right one.

| Program | What it does | Arguments |
|---|---|---|
| `vkm_editor` | Makes a project and changes it. You can play the game in it too | `[project]`. With no window it speaks with an [AI agent](editor/agents.md): `<project> --agent`, and `--agent <port>` and `--hook <port>` for one that an editor has started |
| `vkm_runtime` | Plays the game, in a window or on the whole screen, as the player chose | `[project]` and those below |
| `vkm_server` | Hosts the game for several players, with no window. Nobody plays on it | `[project] [--port N]` |
| `vkm_cook` | Turns the project's art into the files that a game loads | `[project]`, or `--engine` for the engine's own art |

**The runtime** takes four more arguments:

- `--connect host[:port]` joins a server. Without a port it takes the project's `netPort`.
- `--windowed` opens the game in a window, whatever the player chose.
- `--view <name>` shows a debug view in place of the picture, such as `Albedo` or `Depth`. A wrong name prints them all.
- `--bench <plan>` times the game at the views that a file names, and fails when one misses its budget ([Measuring a change](tools/testing.md#measuring-a-change)).

**The server** is a program of its own, and not a switch of the runtime, so it is built without a graphics backend and needs no screen. It listens on the project's `netPort`, unless `--port` names another. It takes up to `maxPlayers` players, and runs at the project's tick rate. It needs a game that says how it is played together ([Running one](net/using.md#running-one)). A runtime also starts it beside itself when the game's menu hosts ([Hosting from the game](net/using.md#hosting-from-the-game)).

**The cook** uses the whole processor. One that fails or is stopped deletes nothing that was cooked before. `vkm` also asks it about a project: `<project> --describe` prints the project as JSON, and `<project> --update [--name N]` makes it a project of this engine's version.

## How a program starts

1. **It finds the engine's folder**, through `engine.json`.
2. **It finds the project.** The first argument names the project's folder, or anything inside it: the program looks there and in each folder above for a `project.json`. With no argument, a packaged game opens its own project. Any other program then has none: the editor shows its start screen, and the rest stop.
3. **It reads `project.json` and opens its log.** The log is in the project's `logs/` and has the program's name. A second program of that name on the same project writes a second file, such as `vkm_runtime-2.log`. A packaged game's log is in the player's own folder ([Who owns a path](io/using.md#who-owns-a-path)). If the program crashes, it leaves a report beside the log ([When something goes wrong](recipes/when-something-goes-wrong.md#when-it-crashes)).
4. **It loads the gameplay module** and gives the main loop the engine's systems.
5. **It opens its window**, if it has one, and then the first scene of the project. After that a server begins to listen, and a runtime joins the server it was told to.

The cook has no main loop and no window, so it does the first three alone. The editor loads the module and the scene each time you open a project in it.

The runtime keeps what the player chose in the player's own folder: `settings.json` for what a settings screen shows (`PlayerSettings`), and `controls.json` for the keys they changed. `vkm bench` reads neither, so every player's machine measures the same frame. On Windows a game or an editor that cannot start has no console to say so, so it shows a message that names its log.

## When a project will not open

The runtime plays a finished game, so it stops at what is missing. The editor is the tool to repair a project with, so it opens what it can.

| What is wrong | `vkm_runtime` | `vkm_editor` | `vkm_cook` |
|---|---|---|---|
| The folder has no `project.json`, nor any above it | stops | stops | stops |
| `project.json` does not parse | stops | stops, but opens it with the defaults from its start screen or menu | stops |
| It was made for another release of the engine, such as 1.0 when the engine is 1.1 | warns and goes on | asks whether to update it | warns and goes on |
| There is no gameplay module in `bin/` | stops | opens, and builds it once | does not need it |
| The module will not load | stops | opens, and keeps the behaviors without running them | does not need it |
| The entry scene will not load | stops | opens the default scene, with an error | fails |
| The project names no entry scene | stops | opens the default scene | cooks every scene and prefab |
| An asset is not cooked, or cannot be | leaves it out and reports it | cooks it as it loads, or reports it | cooks it, or fails |
| A scene names something that is not there | plays with what loaded | opens and reports it | fails |

`vkm_server` does what the runtime does. It also stops when the module has no `vkmSetupNetwork`, or when the port is taken. While the editor has no module, it keeps each behavior as the text in the scene file, so a save loses nothing.

## What it talks to

- **[core](core.md)** has the systems, the clock and all else that the main loop runs.
- **[io](io.md)** finds the project and loads its first scene.
- **[script](script.md)** loads the gameplay module.
- **[net](net.md)** opens the session that a server hosts or a runtime joins.
- **[editor](editor.md)** and **[pipeline](pipeline.md)** do the work of the editor and of the cook. Their programs only start it.
- **[render](render.md)** has the backend, which each program that draws puts in its window.
- **[modules](modules.md)** has vkmPlatform for the window and the crash reports.

## Go deeper

| To | Read |
|---|---|
| Build, play, serve or edit a project with one command | [The command](tools.md#the-command) |
| Know what a project holds | [A project](io/using.md#a-project), and every key of [its settings](reference/settings.md#the-projects) |
| Know what the main loop does in each frame | [The frame, step by step](core/frame.md) |
| Give your game to players | [Ship a game](recipes/ship-a-game.md) |

## Where the code is

- `app/` holds all of it. Open `host_boot.h` first, which every program begins with, then `host.h`, the steps of those that run a world. `engine.h` and `engine.cpp` are the main loop, and `engine_app.h` gives it the systems. Each program has a folder with its `main.cpp`. `backend_choice.h` is the one file that says which graphics backend they draw with.
