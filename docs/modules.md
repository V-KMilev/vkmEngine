# Modules

The engine stands on libraries. Some of them are its own, and do a job that any game engine needs, such as moving bodies or mixing sound. The others come from other people. This page lists them all, with what each one does and who uses it. Read it when you meet a library in the code, or before you add one.

## The ideas

- **A module is a library under `modules/`.** It is not the gameplay module that your project's code builds into. The two share only the word.
- **The engine's own libraries start with `vkm`.** Each is a project of its own, with its own pages, tests and releases. You can use one without the engine.
- **A library knows nothing of the engine.** vkmPhysics moves bodies, and has never heard of an entity or a scene. The engine hands it what it needs and takes back the answer.
- **Each job has one library.** The window is vkmPlatform's and a sound is vkmAudio's, so a question about either has one place to look.
- **A pin says which version is used.** The engine holds each library at one exact commit. A change to a library reaches the engine only when the engine moves the pin.
- **A player's game holds only what it needs.** What reads art files or draws the editor is left out of it.
- **Every library brings its license.** So does a library inside another one, such as LZ4 in Tracy, and so do the compiler's own libraries, which a game needs beside it. The build gathers them all, and each packed game carries them.

## The engine's own libraries

Every C++ name of a library is in a namespace of its own, such as `Vkm::Physics`, and its headers are included by its folder: `"vkm_physics/stepper.h"`.

| Module | Path | What it does | Who uses it |
|--------|------|--------------|-------------|
| **vkmTest** | `modules/vkmTest` | Runs tests, each in a process of its own | Every test of the engine and of the libraries; never in a game |
| **vkmLog** | `modules/vkmLog` | Writes the log, and stops the program when a `VKM_ASSERT` fails | All of the engine, and your game's code |
| **vkmPlatform** | `modules/vkmPlatform` | The window and its input, the thread pool, other programs, the user's folders, crash reports | [app](app.md), [input](input.md), [core](core.md), and what runs on many threads |
| **vkmAudio** | `modules/vkmAudio` | Reads and mixes sounds, and works out what walls and rooms do to them | [audio](audio.md), and the [pipeline](pipeline.md) for reading sound files |
| **vkmNetwork** | `modules/vkmNetwork` | Connects a server and its players, and packs numbers into few bits | [net](net.md) |
| **vkmPhysics** | `modules/vkmPhysics` | Moves bodies, finds what touches, holds joints | [physics](physics.md), and the parts that need its shapes, such as [resource](resource.md) and [particle](particle.md) |
| **vkmOpenGL** | `modules/vkmOpenGL` | Makes every OpenGL object, and builds shaders | The OpenGL backend of [render](render.md), and nothing else |
| **vkmVulkan** | `modules/vkmVulkan` | Will do for Vulkan what vkmOpenGL does for OpenGL | Nobody yet: it holds no code |

## Libraries from others

| Module | Path | Why it is here |
|--------|------|----------------|
| **glm** | `modules/glm` | Vectors and matrices, in all of the engine and in your game's code |
| **json** | `modules/json` | nlohmann/json, which reads and writes the project, its scenes and its settings |
| **stb** | `modules/stb` | Reads image files, writes PNG files, draws a font's letters and makes a texture's smaller sizes |
| **tracy** | `modules/tracy` | The part of the Tracy profiler that runs in the game, when `VKM_PROFILER` is on |
| **imgui** | `modules/imgui` | Dear ImGui, which draws the editor's windows; its `docking` branch, so they can be moved and joined |
| **cgltf** | `modules/cgltf` | Reads glTF and GLB models |
| **ufbx** | `modules/ufbx` | Reads FBX and OBJ models |
| **mikktspace** | `modules/mikktspace` | Makes the tangents that a normal map needs, for a model that brings none |
| **meshoptimizer** | `modules/meshoptimizer` | Joins equal vertices, makes the simpler shapes drawn far away, and puts triangles in the order a GPU draws fastest |
| **xatlas** | `modules/xatlas` | Lays a mesh out flat, so that light can be baked onto it |
| **bc7e** | `modules/bc7e` | Compresses color textures to BC7. The engine makes BC4 and BC5 itself (`src/pipeline/cook/texture/bc4_encoder.h`) |

The last six are for the [pipeline](pipeline.md) alone, and the editor alone draws with ImGui. A game that players get holds none of the seven.

Three more sit inside a library of ours: GLFW in vkmPlatform, miniaudio in vkmAudio and glad in vkmOpenGL. Of them the engine itself calls only GLFW, in the OpenGL backend and the editor ([platform headers](tools/building.md#platform-headers)). One piece of code from others is outside `modules/`: the upscaling shader in `shaders/opengl/post/upscale`, a GLSL port of Lottes's spatial upscale (2021), with its MIT license beside it.

## How a library gets here

Every module but `bc7e` is a Git submodule. `bc7e` is two files of a larger project, so the files themselves are in the tree. The engine's own libraries follow the `master` of their repositories.

To change a library of ours, commit in that library's repository first, and then move the pin with a commit in the engine.

To add a library from others, build it in `modules/CMakeLists.txt`, give it a row here that says why it is needed, and name its license, its notice if it has one, and the terms of any library inside it in `cmake/licenses.cmake`. The tests fail while a row is missing.

## What it talks to

- **[app](app.md)** opens the log and the window when a program starts.
- **[core](core.md)** says [how work is spread](core/threading.md) over the thread pool.
- **[physics](physics.md)**, **[audio](audio.md)**, **[net](net.md)**, **[render](render.md)** and **[pipeline](pipeline.md)** are each built on the libraries in their rows above.
- **[tools](tools.md)** builds them all with the engine, and runs the tests of the engine's own.

## Go deeper

| To | Read |
|---|---|
| Use one of the engine's libraries | Its own guide, `README.md` in its folder |
| Know how one works inside | `docs/how-it-works.md` in its folder |
| See how they are built into the engine | [Building the engine](tools/building.md#cmake-targets) |
| Send a change to one | [Contributing](../CONTRIBUTING.md) |

## Where the code is

- `modules/` holds each library in a folder of its own. `modules/CMakeLists.txt` adds them to the build, and says why each is built the way it is.
