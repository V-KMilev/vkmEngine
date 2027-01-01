# Building the engine

This page is for working on the engine itself. It says how to configure and build it, what each part of the build makes, and how to make an SDK or the engine that a player's game runs on. To make a game from an installed SDK, read [Getting started](../getting-started.md) instead. Tests and timing have [their own page](testing.md).

## What you need

- CMake 3.28+ and Ninja. From a clone, `tools/vkm toolchain cmake ninja --path` fetches the versions that a release is built with, and prints the folders to put on your `PATH`.
- Python 3.8+, which runs `tools/vkm`.
- Git LFS, installed before the clone. Images, sounds, HDR maps, terrains and the `.glb` and `.bin` files of models are kept in it (`.gitattributes`).
- A GPU and a driver with OpenGL 4.5.
- On Linux, the headers of the window system. On Debian and Ubuntu they are these packages, which the CI installs too:

<!-- snippet: ../../.github/workflows/build.yml -->
```yaml
    libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev
    libwayland-dev libxkbcommon-dev
    libgl1-mesa-dev libegl1-mesa-dev
```

Then clone it:

```bash
git lfs install                          # once a machine
git clone <repo-url>
cd vkmEngine
git submodule update --init --recursive
```

The configure stops at a clone that lacks the libraries or the art, and says how to get them.

You need no compiler. A configure that names none builds with the pinned GCC, or with the pinned Clang when you pass `-DVKM_COMPILER=clang`. `vkm toolchain` fetches it ([why it is pinned](../getting-started.md#the-toolchain-pin)).

To build with a compiler of your own, name it with `-DCMAKE_CXX_COMPILER=...` or a toolchain file, or pass `-DVKM_PINNED_TOOLCHAIN=OFF` to take the system's. On Windows its folder must also be on the `PATH`, where CMake looks for its `windres`. It must be Clang, or GCC 12 or newer, because the test library asks for that. `vkm` then builds a game's module with the same compiler. A cross build must also name `CMAKE_CROSSCOMPILING_EMULATOR`, because the build runs the cook that it makes. Without one the configure stops.

## Build and run

```bash
cmake -B build -G Ninja
cmake --build build

./build/bin/vkm_editor <project>    # edit a project
./build/bin/vkm_runtime <project>   # play it
./build/bin/vkm_cook <project>      # cook its assets, no window
./build/bin/vkm_server <project>    # serve it, no window
```

A configure with no build type gets `RelWithDebInfo`. Asserts stay on in every build type, also in `Release`. Turn them off in a tree that you profile, with `-DVKM_ASSERTS=OFF`.

These programs run what was built last. `tools/vkm run <project>` builds the module and cooks first ([the commands](../tools.md#the-command)). Each one stops cleanly on Ctrl+C, when its terminal closes, when the `vkm` that started it asks it to and, on Linux, on SIGTERM. So when `timeout 10 vkm_runtime ...` answers 124, it started and ran.

The programs land in `build/bin/` beside `engine.json`, the file that describes the build. The programs and `vkm` read from it where everything is, and which compiler and switches it was built with ([Where the engine is](../io/inside.md#where-the-engine-is)).

A module built with another tree's flags may be refused, or may disagree with the engine about code they share. So each build tree writes its own modules of the projects it builds, which are the examples and the tests' projects:

| Tree | Writes such a project's module to | Its programs load it from |
|------|-----------------------------------|------------------------|
| `build/`, the tree `tools/vkm` uses | the project's own `bin/` | the project's `bin/` |
| any other: `build-clang/`, `build-asan/`, a cross build | `bin/<the project's folder>/` beside its programs, as engine.json's `projectModules` says | the same |
| `build-shipping/` | nothing: it builds no project | a package's own `bin/` |

**These projects build the way a game does.** Each one's `CMakeLists.txt` also works alone, through `find_package(vkmEngine)`, as a project of `vkm new` does. The engine's own build adds them with `cmake/tree_project.cmake`, and holds them to the engine's warnings. Both ways call `vkm_add_gameplay_module()` (`cmake/gameplay_module.cmake`). It compiles every `.cpp` under `src/` with the behavior API precompiled, puts [the shared libraries of the game's own](../recipes/bring-a-library.md) beside the module, and refuses an engine of another minor release than the project's `engineVersion`.

## CMake targets

| Target | Type | What it is |
|--------|------|------------|
| `vkm_core` | Shared lib | The engine but the render system: ECS, resources, IO, the systems, input, debug. It does not hold the frame loop, so a gameplay module that links it cannot reach the loop |
| `vkm_render` | Shared lib | The render system and the interface a backend implements (`src/engine/system/render/`). The programs link it, a gameplay module never |
| `vkm_platform`, `vkm_audio`, `vkm_network`, `vkm_physics` | Static libs | Four of the engine's own libraries, linked whole into `vkm_core`, so one binary holds them |
| `vkm_log`, `vkm_opengl` | Shared libs | The log, which everything links, and the library under the OpenGL backend |
| `vkm_backend_gl` | Static lib | The OpenGL backend |
| `vkm_backend_gl_editor` | Static lib | What the backend draws for the editor alone: previews and ImGui (`src/backend/opengl/editor/`). The editor and the render tests link it, a shipping engine never |
| `vkm_image` | Static lib | Reads the images that a program opens by path, such as a project's icon (`src/image/`) |
| `vkm_pipeline` | Static lib | The importers and the cook (`src/pipeline/`). The editor and the cook link it, the runtime never |
| `vkm_editor_core`, `vkm_editor` | Static libs | The editor's core, with no ImGui, and its UI |
| `vkm_build_info` | Interface lib | The build stamp: the branch, and the commit and version of every repository (`cmake/build_stamp.cmake`) |
| `vkm_app` | Static lib | The files of `app/` that every program shares: the `Engine`, the start of a program, the default systems, the choice of backend. The programs and the tests link it, a module never |
| `vkm_bench` | Static lib | The runtime's bench (`app/runtime/bench_system.cpp`), compiled once for `vkm_runtime_app` and the two test programs that run it |
| `vkm_warnings` | Interface lib | [The warnings](#compiler-flags) of the engine's own targets |
| `<project>_module` | Shared lib | A project's gameplay module, `game.dll` or `libgame.so`, into its `bin/` |
| `vkm_runtime_app`, `vkm_editor_app`, `vkm_cook_app`, `vkm_server_app` | Executables | The programs, run as `vkm_runtime`, `vkm_editor`, `vkm_cook` and `vkm_server`. On Windows the runtime and the editor open no console |
| `vkm_engine_assets` | Custom | [The engine's own files](../pipeline/importing.md#the-engines-own-files), cooked by `vkm_cook --engine` into the tree's own `cooked/`, again whenever one of them or a shader changes |
| `vkm_engine_tests`, `vkm_e2e_tests`, `vkm_render_tests`, `vkm_physics_hash` | Executables | [The tests](testing.md#tests), never installed |
| `docs` | Custom | The API reference, made by Doxygen into `build/docs/html` where CMake finds Doxygen (`cmake/docs.cmake`) |

`vkm_core` is a shared library so that a gameplay module uses the engine's one copy of everything. With a copy of its own it would have its own type registry and its own singletons. The runtime links neither the pipeline nor the editor, so it holds no importer and no ImGui. On Windows every program and test runs with UTF-8 as its code page (`cmake/utf8_code_page.cmake`), because the C libraries open paths with a narrow `fopen`.

## Installing an SDK

`cmake --install build --prefix <sdk>` makes an **SDK**, which is what games are built with:

```
<prefix>/README.md  <prefix>/LICENSE   where to begin, and the engine's license
<prefix>/vkm, vkm.cmd   the command
<prefix>/bin/           the programs, the shared engine and its compiler's runtime, engine.json, the command's code
<prefix>/include/       the engine's public headers and the library headers they reach
<prefix>/lib/cmake/vkmEngine/   what find_package(vkmEngine) loads, and the gameplay-module recipe
<prefix>/shaders/  <prefix>/assets/  <prefix>/cooked/   the engine's shaders, its own files and their cook
<prefix>/templates/  <prefix>/examples/   what vkm new copies
<prefix>/docs/  <prefix>/CONTRIBUTING.md  <prefix>/CHANGELOG.md   the manual, without its pictures and the API's pages, and what is new
<prefix>/python/        the pinned Python, when VKM_PYTHON names it
<prefix>/shipping/      the shipping engine, when VKM_SHIPPING_ENGINE names it
<prefix>/licenses/      the licenses of the engine, its modules and its compiler's runtime (cmake/licenses.cmake)
```

On Linux an SDK may need the glibc that it was built with, or a newer one. The configure writes that version into the SDK's `README.md`.

`cmake --build build --target package` packs the same into one archive with CPack. From an SDK, `vkm package` copies into a game's `engine/` folder only what that game reads, as the cook lists it ([a package](../pipeline/importing.md#a-package)).

### The shipping engine

A packaged game runs on an engine of its own, built with `VKM_SHIPPING`. It is a `Release` build without asserts, the profiler, debug drawing and the driver's debug output. It keeps its debug info, which `vkm package` splits out as symbols, so that a player's crash can be read. The build makes only the runtime, the server and what they load.

`vkm package` builds it when it needs it. To build it by hand:

```bash
cmake -B build-shipping -G Ninja -DVKM_SHIPPING=ON
cmake --build build-shipping
```

A game's module is built against it into the project's `build/shipping/`. An SDK carries one when the tree it is installed from names it (`-DVKM_SHIPPING_ENGINE=$PWD/build-shipping`). From an SDK without one, `vkm package` refuses, and `vkm package --development` packages on the development engine, for testing.

### CI and releases

Nothing runs on a push. A branch is built by hand, with `gh workflow run ci.yml --ref <branch>`, and a version tag (`vX.Y.Z`) runs `.github/workflows/release.yml`. Both run the same jobs, from `.github/workflows/build.yml`, with GCC and Clang on Linux and Windows:

- **Build** makes the shipping engine and the SDK, and packs it.
- **Test** builds everything, cooks the examples, and runs every test but the GPU's.
- **GPU suite** runs the GPU's tests on a software renderer, on Linux.
- **Use the SDK** installs the archive on a clean machine, makes, builds and packs games with it, starts and stops the server of each package that has one and, on Windows, removes the engine again.

A compiler warning fails the build. A release then publishes the archives, the examples as games, the installers and `SHA256SUMS`, with its notes from `CHANGELOG.md`. Last, it has the website built again, by the address in the repository's secret `SITE_DEPLOY_HOOK`.

## Shaders

GLSL lives in `shaders/opengl/`, a folder for each program. The folders are grouped by the stage that runs them, as the passes of the backend are: `scene/`, `light/`, `post/`, `overlay/` and `offline/`, and `editor/` for the editor's own. Code that programs share is in `include/` and is named by its file alone (`#include "camera.glsl"`). Code that one family of programs shares sits in the family's folder.

A program's variants are its folder built with defines: `Vkm::OpenGL::Shader("scene/forward/pbr", {"BAKED"})`. The loader reads `vertex.shader`, `fragment.shader` and an optional `geometry.shader`, or `compute.shader`. It resolves each `#include`, and puts the engine's constants in front ([the shader prelude](../render/lighting-inside.md#limits-and-the-shader-prelude)). It finds a program from the engine's folder (`shaderPath()`), never from the working directory.

## Platform headers

The engine includes no header of the operating system ([What must stay true](../core/architecture.md#what-must-stay-true)). `vkm_platform/windows_api.h` is vkmPlatform's one way to the Windows headers, and no other code uses it. `vkm_platform/glfw_api.h` is the one way to GLFW. It compiles only where the target links `glfw` itself, which the backend, the editor and the engine's tests do. `vkm_core` passes GLFW's path to nobody, so a game cannot include it.

## What a change rebuilds

A change to a header rebuilds every file that includes it, directly or through another header. These rules keep that set to the files that use what changed. Each is a test of the docs suite (`tests/docs/check_docs.py`) that reads the includes of the source, so none needs a build.

| Rule | Test |
|------|------|
| A file includes a component's header only if it names one of the header's types. `scene_component_types.h`, which gathers every component for the walkers below, is the exception | `test_a_file_includes_a_components_header_only_to_name_it` |
| Only the walkers that need the type of every component include `scene_component_types.h`: the component commands, entity snapshots and prefab overrides of the editor's undo, what an AI agent finds and changes in a scene, and in the tests the round trip of every component and the ranges of the shipped scenes' values | `test_only_the_named_walkers_include_every_scene_component` |
| No header includes every component, or the code compiled for each one (`component_rows.h`, `component_cards.h`). The row and the card of a component are compiled in a file of its folder ([ComponentSerializer](../io/inside.md#componentserializer)) | `test_no_header_includes_every_scene_component_or_its_code` |

The engine's larger libraries and its test programs precompile the standard and glm headers that most files include (`cmake/precompiled_headers.cmake`), and the editor's UI precompiles ImGui too. A file still includes every header it names. The Test job of CI builds with Clang without them (`-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON`), so a file that misses an include fails there.

A compiler cache is optional, and the build asks for none. With ccache, configure with `-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache`, and set `CCACHE_BASEDIR` to the folder that holds the trees and `CCACHE_NOHASHDIR=true`, so one tree's build reuses what another tree of the same layout compiled. An object reused that way keeps the first tree's build folder in its debug information. ccache reuses an object built with a precompiled header only with `CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime`, as its manual says.

## Compiler flags

The engine's targets link `vkm_warnings`: `-Wall -Wextra -Wpedantic` and a few more. Each library of ours sets nearly the same itself, as it also builds without the engine. Clang adds `-Werror=documentation`, so a `@param` that names no parameter fails the build. Our code is strict C++17. The include paths of other libraries are `SYSTEM`, so their headers warn of nothing.

Two flags keep the physics the same on every machine ([determinism](../physics/inside.md#determinism)):

- `-ffp-contract=off`, on `vkm_core` and `vkm_physics`, keeps the compiler from fusing `a * b + c` into one multiply-add. The fused form rounds once and the written one twice, so the results would differ. The flag is public, so a gameplay module that predicts on a client compiles the same math as the server's.
- `-fno-fast-math`, on `vkm_physics`, keeps the compiler from reordering a sum or taking a NaN for a number. It is public too.

With GCC every target also vectorizes as at `-O2` (`-fvect-cost-model=very-cheap`), because GCC compiles some loops to wrong results with the model of `-O3`.

`RelWithDebInfo` keeps line tables only (`-g1`), enough for a backtrace or a profiler to name the function and the line. Use a `Debug` build to step with locals. A gameplay module keeps its debug info (`-g`) in `Release` too, because an installed engine is a `Release` build and a game is debugged on it. The tests' own code, `vkm_engine_harness` and the binaries that link it, compiles at `-O1` in `Release` and `RelWithDebInfo`; the engine it tests keeps its flags.

### Sanitizers

A build tree of its own, with every target under AddressSanitizer and UndefinedBehaviorSanitizer:

```bash
cmake -B build-asan -G Ninja -DVKM_SANITIZE=address,undefined -DVKM_PROFILER=OFF
cmake --build build-asan
export ASAN_OPTIONS="handle_segv=0 handle_sigbus=0 handle_sigfpe=0"
ctest --test-dir build-asan -LE '^gpu$'
ASAN_OPTIONS="$ASAN_OPTIONS:detect_leaks=0" ctest --test-dir build-asan -L '^gpu$'
```

Run it after you touch code that reads bytes the process did not write: the cooked readers, the scene and prefab loaders, the network. The `handle_` options leave a crash to the tests of the crash report, and the GPU tests look for no leaks, because a graphics driver can leak a little in every program. Two tests of vkmPlatform fail in this tree. One is of a program that has no memory for another thread, which AddressSanitizer needs more of. The other opens a window on X11, where the system's libX11 leaks a little.

A tree under ThreadSanitizer, with the pinned Clang:

```bash
cmake -B build-tsan -G Ninja -DVKM_COMPILER=clang -DVKM_SANITIZE=thread -DVKM_PROFILER=OFF
cmake --build build-tsan
TSAN_OPTIONS="halt_on_error=1 die_after_fork=0 handle_segv=0 handle_sigbus=0 handle_sigfpe=0" ctest --test-dir build-tsan -LE '^gpu$'
```

Run it after you change what a parallel loop, a batch or a task touches. The thread-count tests show that a frame comes out the same with any number of workers (`tests/render/render_view.cpp`, `tests/net/lag.cpp`); only this shows two threads touching the same memory with nothing ordering them, which can still come out the same in every run. `die_after_fork=0` lets the tests that fork a child go on, and the `handle_` options leave a crash to the tests of the crash report. One test of vkmPlatform fails there, on a program that has no memory for another thread: its limit does not stop the sanitizer's. The GPU tests are left out, because the driver runs threads of its own that the sanitizer cannot see into.

## Build definitions

| Define | Scope | Purpose |
|--------|-------|---------|
| `VKM_LOG_ASSERTS` | vkm_log (public) | From `VKM_ASSERTS`, which is on but in a shipping engine: `VKM_ASSERT` runs in every file that links vkmLog, whatever the build type |
| `VKM_OPENGL_CHECKS` | vkm_opengl (private) | Set in a `Debug` build alone: GL's error queue is read after every call, a round trip to the driver each |
| `VKM_PHYSICS_PROFILER=1` | vkm_physics (private) | From `VKM_PROFILER`: the step's phases are Tracy zones |
| `VKM_PLATFORM_PROFILER=1` | vkm_platform (private) | From `VKM_PROFILER`: the pool's pieces, tasks and joins are Tracy zones |
| `VKM_PROFILER=1` | vkm_core (public) | [Tracy's](testing.md#profiling-with-tracy) CPU and GPU zones (`src/engine/base/profiler.h`). On unless the build type is `Release`, off under a multi-config generator, always off in a shipping engine |
| `VKM_SHIPPING=1` | a shipping tree | No debug drawing, no network state lines, no driver debug output |
| `GLM_ENABLE_EXPERIMENTAL`, `GLM_FORCE_XYZW_ONLY` | glm (interface) | In every target, so they all see one vector layout: plain `x`, `y`, `z`, `w`, no `r`, `g`, `b`, `a` |
| `VKM_ENGINE_VERSION` | vkm_core (public) | The engine's version, which a program checks a gameplay module against |
| `APP_BRANCH`, `APP_COMMIT_HASH`, `APP_BUILD_DATE`, `VKM_LIBRARIES(X)` | generated/build_stamp.h | What the build was made from, for the About box and the boot banner |
