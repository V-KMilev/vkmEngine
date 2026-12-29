# Getting started

In about an hour you install the engine, make a game of your own, change it in the editor and in code, and pack it for a friend. You need to know a little C++. You need to know nothing about game engines.

To change the engine itself instead, start with [contributing](../CONTRIBUTING.md).

## What you need

- A computer with Linux or Windows on an x86-64 processor, and a graphics driver with OpenGL 4.5.
- On Linux, a system no older than Ubuntu 22.04, Debian 12 or Fedora 36, and the C library's headers. Most systems install them with their compiler. If yours has none, run `sudo apt install libc6-dev` (Debian, Ubuntu) or install `glibc-devel` (Fedora).

You need no compiler. The first build fetches the right one ([the toolchain pin](#the-toolchain-pin)).

## Install

On Linux:

```sh
curl -fsSL https://github.com/V-KMilev/vkmEngine/releases/latest/download/install.sh | sh
```

On Windows, in PowerShell:

```powershell
irm https://github.com/V-KMilev/vkmEngine/releases/latest/download/install.ps1 | iex
```

This installs the newest release for you alone, and needs no administrator. You get two things: the command `vkm`, and the editor, which is **vkmEngine** in your app menu. Open a new terminal, so that it finds `vkm`; some Linux systems need you to log in again first. If a download fails, run the line again. One install runs at a time: while the folder `vkmEngine.new` is beside the engine's, another is refused, and if no install is running, a stopped one left it and you delete it.

Keep your projects outside the engine's folder, because installing again replaces that folder. Your projects stay when you remove the engine. To remove it, run `uninstall.sh` in the engine's folder on Linux (`~/.local/share/vkmEngine`), or use Apps & features on Windows.

The releases come built with GCC and with Clang, and your game's code builds with the same one. You get GCC unless you ask for Clang: `curl ... | VKM_COMPILER=clang sh`, or `$env:VKM_COMPILER = "clang"` before `irm`. `VKM_VERSION=<version>` names another release. You can also unpack a release archive anywhere and run the `vkm` in it, with no install.

## Your first project

```sh
vkm new mygame
cd mygame
vkm run
```

The first run takes a while, because it downloads the compiler. Then a window opens. A cube turns over a floor, a ball drops on it, and the cube turns the other way.

`vkm run` did three things. It built the C++ in `src/` into a library, the **gameplay module**. It **cooked** the art in `assets/`, which means it turned the files into the form a game loads. Then it played the project. Run it again and it starts at once, because it builds and cooks only what changed. So `vkm run` is the one command to repeat while you work.

When something does not build or start, run `vkm doctor`. It says what to fix.

A project remembers the engine it was made for, as `engineVersion` in its `project.json`. With an engine of another minor release, such as 1.3 instead of 1.2, the build stops and names both. `vkm update`, or **Update and Open** in the editor, then moves the project to your engine. It warns of each setting in `project.json` that it cannot read, and leaves it in the file for you to mend. Your code and your scenes may need changes too: the [changelog](../CHANGELOG.md) lists them for each release, under **Breaking**.

## Change it in the editor

```sh
vkm edit
```

1. The **Hierarchy** lists what the scene holds: a camera, a sun, a floor, the cube, which is called Spinner, and a ball. Each is an **entity**. Click **Spinner**.
2. The **Inspector** shows its **components**, a card for each: where it is, how it looks, how it collides. One card holds its **behavior**, the C++ code that turns it. Find **Degrees Per Second** there and set it to 360.
3. Press **Play** (Ctrl+P). The cube turns four times as fast, in the same window. Change the number while it plays, to see what you like.
4. Press **Stop** (Ctrl+P again). The scene is back as it was before Play, so nothing you try while it plays can do harm.
5. The plus button in the Hierarchy makes a new entity. Make a **Cube**, and move it with the arrows drawn on it.
6. Save with Ctrl+S, close the editor, and run `vkm run`. The game plays what you saved.

**Help > Keys & Mouse** lists the keys, and how to fly around the scene.

## Change the code

Open `src/game.cpp` in any text editor. If it marks the engine's headers as missing, [point it at the file that says where they are](recipes/when-something-goes-wrong.md). The cube's behavior is the class `Spinner`. Its functions are **hooks**, which the engine calls: `onStart` once, `onFixedUpdate` in every tick of the game's time, and `onCollisionEnter` when something hits the cube.

Make the cube throw the ball back up. How fast the ball goes is in its `Rigidbody`, and a file includes the header of each component it names, so add this one at the top of the file:

```cpp
#include "ecs/component/physics/rigidbody.h"
```

Then give the last hook one more line:

```cpp
void Spinner::onCollisionEnter(const Collision& hit) {
    LOG_INFO("Spinner hit by entity %u; turning the other way", hit.other.slot());
    degreesPerSecond = -degreesPerSecond;
    if (Rigidbody* body = tryGet<Rigidbody>(hit.other)) body->linearVelocity = {0.0f, 6.0f, 0.0f};
}
```

Save the file and run `vkm run`. Now the ball jumps each time it lands on the cube. With the editor open, use **File > Build** (Ctrl+B) instead: it builds the code and loads it, and you need not close anything.

The number that you changed in the editor is a member of this class, in `src/game.h`. The block at the end of that file lists the members that the editor shows and saves. [Your first behavior](script/using.md#your-first-behavior) writes a whole one, step by step.

## What a project is

```
mygame/
    project.json      the game's name, version, engine and the scene it opens
    CMakeLists.txt    finds the engine, and builds every .cpp under src/
    src/              your gameplay code
    assets/           your art, and how each file of it is read
    scenes/           your saved scenes
    prefabs/          your saved prefabs, entities you can place many times (made with the first one)
    build/  bin/  cooked/  logs/  dist/    made by the tools, and ignored by Git
```

- A new `.cpp` under `src/` is in the next build. You edit no list.
- To bring in a model, an image or a sound, drop its file on the editor, or put it under `assets/`.
- To use a library in your code, link it in `CMakeLists.txt` with `target_link_libraries(game_module PRIVATE ...)`. Link it as a static library: a package carries no shared one of the game's own, so `vkm package` refuses a game that needs one.

[Projects, scenes and files](io/using.md) says what every file is for.

To start from a finished game instead, copy one of the examples. In Light the Town one player lights the lamps of a town against the clock, over two levels. In Paintball two to four players paint each other online in rounds, and one player alone practices on a range. Each example's README walks through all of its code. Any project can be copied the same way, by its folder:

```sh
vkm new town -t light_the_town
vkm new arena -t paintball
vkm new mygame2 -t ~/games/mygame
```

## The commands

`vkm -h` lists every command, and `vkm <command> -h` explains one, with examples. They work from any folder inside your project. [The command](tools.md#the-command) shows them on one screen. The editor's menus run the same commands, and their output is in its Console.

## Shipping

```sh
vkm package
```

This makes a folder in `dist/`, such as `mygame-0.1.0-linux-x64`, which holds all that a player needs and nothing more. Send it whole. The player runs `bin/mygame` in it. It plays on the system you built it on, Linux or Windows, and on Linux that system may be no older than yours. Your source art and your code stay with you.

**An asset that only your code names is not packed** ([a package](pipeline/importing.md#a-package)). Name it in a field of a behavior instead, and set the field in the editor. [Ship a game](recipes/ship-a-game.md) has the rest: the icon, reading a player's crash, a server to host, and one file to send.

## The one convention that will catch you

**Forward is `-Z`, right is `+X` and up is `+Y`.** Nothing warns you when you take the wrong axis. The scene only looks wrong, and often dark. So do not write an axis by hand: ask `Math::computeForward`, `Math::computeRight` or `Math::computeUp` (`base/math/rotation.h`) for a direction.

## The toolchain pin

Your code is built against libraries of the engine that are already built. Both must come from the same compiler, or the game could crash in a place that has nothing to do with the mistake. So every release of the engine names one exact version of GCC and one of Clang, with the CMake and the Ninja that go with them. `vkm` fetches the compiler that your engine was built with. The tools are downloaded once, checked, and kept in `~/.cache/vkm/tools` (`%LOCALAPPDATA%\vkm\tools` on Windows). Set `VKM_TOOLS_DIR` to keep them elsewhere.

A build with another compiler stops and says so. A module that was built for another version of the engine is refused when the game starts, and `vkm build` makes a new one.

## Where to go next

| To | Read |
|---|---|
| Do one thing, such as move a character, play a sound or show a score | [Recipes](recipes.md) |
| Find out why the game does what you did not mean, or crashes | [When something goes wrong](recipes/when-something-goes-wrong.md) |
| Understand entities and components | [ecs](ecs.md) |
| Write gameplay | [script](script.md), and [Behaviors in a game](script/using.md) |
| Know the editor better | [editor](editor.md) |
| Find the page of anything else, such as light, physics or menus | [The parts of the engine](README.md) |
| See all that the engine can do | [Features](features.md) |
