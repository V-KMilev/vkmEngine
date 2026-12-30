# Tools

This part is what stands around the engine: the command that builds and runs a game, the build of the engine itself, and the tests. Read this page when you want to know which command does what, or when you are about to build, test or measure the engine.

## The ideas

- **`vkm` is the one command.** It makes a project, builds it, plays it, opens it in the editor and packs it for players. The editor runs the same command behind its buttons.
- **A project's code becomes a module.** `vkm build` compiles your C++ into one library, and the engine's programs load it. The engine itself is never built again for your game.
- **Art is cooked.** `vkm cook` turns your art files into the form a game loads. Only what changed is built or cooked again, so a second run starts quickly.
- **The compiler is pinned.** The engine names one exact version of each compiler and tool, and `vkm` fetches it. So your module always fits the engine, and every computer builds with the same tools.
- **An SDK is the engine ready to use:** its programs, its headers, the templates, the examples and this manual. You make games with it and need no source of the engine.
- **The shipping engine** is the one a player's game runs on. It is built for speed and leaves out the checks and drawings that help you while you work.
- **A test says what works.** Each one is named for a promise, such as a stack of boxes that stands. The tests run the engine the way a game or a user does.
- **A change to speed is measured.** `vkm bench` plays the packed game from places you chose and fails when its frames take longer than you allowed.

## The command

Run `vkm` from anywhere inside a project's folder, or give it the folder. In the engine's own source it is `tools/vkm`.

| To | Run |
|---|---|
| Make a project | `vkm new mygame` |
| Build it and play it | `vkm run` |
| Play it as several players on this computer | `vkm run --players 2` |
| Open it in the editor | `vkm edit` |
| Host it for other computers, with no window | `vkm serve` |
| Let an AI agent, which starts it, see the open project | `vkm mcp` |
| Only build its code, or only cook its art | `vkm build`, `vkm cook` |
| Pack the game for players | `vkm package` |
| Time the packed game | `vkm bench` |
| Find out why something does not build or start | `vkm doctor` |
| Move it to a newer engine | `vkm update` |
| Fetch the pinned compiler and tools yourself | `vkm toolchain` |
| Delete what the tools made | `vkm clean` |

`vkm <command> -h` explains one, with examples. `new` starts from a template or from an example, which are whole projects in the engine's folder.

## How the engine is built

The engine builds with CMake and Ninja, and a first configure fetches the pinned compiler. The build makes the programs, the libraries they load, the examples and every test, and it cooks the engine's own files. It also writes a small file beside the programs that says where everything is. `vkm` and the programs read that file, so they work the same from a build and from an SDK.

To pack a game, `vkm` needs a second build, the shipping engine. From source it makes that build itself. An SDK brings it ready made.

## What it talks to

- **[app](app.md)** holds the programs that `vkm` starts.
- **[pipeline](pipeline.md)** does the cooking behind `vkm cook`, and lists the files that a package needs.
- **[script](script.md)** loads the module that the build makes, and loads it again when it changes.
- **[editor](editor.md)** runs the `vkm` commands and shows what they print.
- **[modules](modules.md)** lists the libraries that the build takes in.

## Go deeper

| To | Read |
|---|---|
| Install the engine and make a first game | [Getting started](getting-started.md) |
| Build the engine, choose a compiler, make an SDK, find a target or a flag | [Building the engine](tools/building.md) |
| Run the tests, write one, renew a reference picture, time a game, find what is slow | [Testing and measuring](tools/testing.md) |
| Write your first test | [Add a test](recipes/add-a-test.md) |
| Give your game to players | [Ship a game](recipes/ship-a-game.md) |
| Send a change to the engine | [Contributing](../CONTRIBUTING.md) |

## Where the code is

- `tools/` holds the `vkm` command, in Python. Start with `tools/vkmcli/cli.py`, which lists the commands. `tools/toolchain.json` names the pinned tools, and `tools/install/` has the scripts that install an SDK.
- `cmake/` holds the recipes of the build, one job in each file. `cmake/gameplay_module.cmake` is the one every project builds with.
- `tests/` holds the engine's tests, a folder for each part, and `tests/docs/` checks these pages.
- `templates/` holds the project that `vkm new` copies.
- `examples/` holds two finished games to play, read and start from.
