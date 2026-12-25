# vkmEngine

A C++ game engine: an editor, a runtime, and `vkm`, the command that builds, runs and packages your game. This copy runs on @_runs_on@.

## Start

Open the editor - from your app menu if you used the installer, or `bin/vkm_editor` here - and pick New Project, or one of the examples.

Or from a terminal:

```sh
vkm new mygame                  # a project from the default template
vkm new mygame -t <example>     # a copy of an example
cd mygame
vkm run                         # build, cook and play it
vkm edit                        # open it in the editor
vkm package                     # the game a player gets, under dist/
```

The first build downloads the compiler, CMake and Ninja this engine is built with (a few hundred MB, once). `vkm doctor` checks everything and says what to fix.

## What is here

```
vkm, vkm.cmd     the command
bin/             the editor, runtime, cooker and server
examples/        projects to learn from; `vkm new mygame -t <name>` copies one
templates/       what a new project starts from
docs/            the manual of this release
CHANGELOG.md     what is new, and what to change in a project made for an older release
shipping/        the engine a packaged game runs on
include/ lib/    what your game's code compiles against
python/          the Python vkm runs on
shaders/ assets/ the engine's own data
cooked/          the engine's assets, in the form a game loads
licenses/        the licenses of the engine and of every library in it
```

The manual is in `docs/`, and at https://vkmengine.com/docs/.
