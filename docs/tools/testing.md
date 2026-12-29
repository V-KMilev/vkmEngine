# Testing and measuring

This page says how to run the engine's tests, how one is written, and how to renew the pictures some of them compare with. It also says how to measure a change to speed, and how to find where a frame's time goes. Read it before you change the engine, as every change comes with its test.

## Tests

The tests are built with the engine, so a build is all you need. CTest runs them:

```bash
ctest --test-dir build                  # everything this machine can run
ctest --test-dir build -L '^physics$'   # one part
ctest --test-dir build -LE '^gpu$'      # all but the GPU's
ctest --test-dir build -LE '^play$'     # all but the whole games
./build/bin/vkm_engine_tests "physics: joints hold a chain at its length, take the one they begin with when given none, and hold nothing alone"
```

Each test is a ctest of its own, named `<area>: <promise>`. The area is the source folder that the test is about, and it is the test's label too. CTest asks each binary for its tests, so there is no list to keep.

| Runs | Tests | Needs |
|------|-------|-------|
| `vkm_engine_tests` | every part but what the GPU draws, `tests/<area>/<topic>.cpp`, and the backend's parts that need no device, `tests/backend/<api>/` | the art that Git LFS holds; no GPU or display |
| `vkm_e2e_tests` | the hosts, the examples and a package, run as a user runs them, `tests/e2e/`, and whole games of the examples, `tests/play/`, all labeled `e2e` | the art that Git LFS holds, and the hosts and the examples' modules, which it is built after; no GPU or display |
| `vkm_render_tests` | what the GPU draws, `tests/render/opengl/`, labeled `gpu` | an EGL device |
| `tests/cli/*.py` | `tools/vkm`, the installer for Linux and the start of the engine's configure, run as a user runs them | Python |
| `tests/docs/check_docs.py` | `docs: the docs and the tree agree` | Python and Git |
| `vkm_physics_hash` | `determinism:` the stress project ends in the recorded state at 1, 2 and 3 steps a frame, and on pools of 0, 1 and 2 workers and a game's | no GPU or display |

A library under `modules/` that is the engine's own has its tests in its own repository, and they run there alone. Its `CONTRIBUTING.md` says how.

### How a test is written

[Add a test](../recipes/add-a-test.md) writes one, step by step, and lists the stages that a test may stand on, from one system to a server with its clients. Each test runs in a process of its own, with a scratch folder of its own. These facts come up later:

- **A project of the test's own:** `openProject()` makes an empty one in the scratch folder (`tests/harness/projects.h`).
- **A project of the tree:** `openTreeProject()` opens it without its module, because the test binary is a module itself, and its behaviors could share a name with the project's. A test names only the projects in `tests/projects/`, which are built with the tests and never installed or packaged. It names no example, because an example is free to change. Only `tests/play/` does.
- **A gameplay module:** `tests/fixture/` holds the ones that the script tests load.
- **A test that this machine cannot run** calls `skip()`.
- **A wait for what takes its own time**, such as a read on a worker or another program, is `WAIT_FOR(condition)`. It has no limit and says what it waits for, so ctest's `--timeout` ends a test that waits for what never comes. Work done between two looks goes in a named lambda, whose name is what it says.

### Whole games

`tests/play/` plays the examples by their keys and their menus, from the first screen to the last, and holds them to the rules that their READMEs promise. A game's rule and its test change together. Light the Town is walked along ways that are written down (`tests/play/lamplighter.cpp`), as its lamps stand still. In Paintball a server and its players run in step in one process, each player hunts the others, and a referee looks at every one of them after every frame (`tests/play/referee.h`). Its rules are the same on every system, so its rounds are played on Linux only.

### Tests of the picture

`vkm_render_tests` draws through the editor's backend into an off-screen EGL surface (`tests/render/opengl/gpu.h`). Without a device its tests are skipped, or fail when `VKM_GPU_REQUIRED=1`. On a software driver set `VKM_NO_STAND_INS=1`, as GitHub's run does: a test's world then leaves out the [stand-ins](../render/arrival.md#the-stand-ins), which a card draws in a moment and such a driver in minutes. A fact that is stated once in C++ and again in GLSL is compared with its twin on the GPU (`blocks.cpp`, `Probes`).

Some tests compare a frame with a reference picture in `tests/render/opengl/pictures/`. Two GPUs do not draw exactly alike, so a picture is compared only on the renderer that `renderer.txt` in that folder names. When a change is meant to alter the picture, make the pictures again on that GPU, look at each one, and commit them with the change:

```sh
VKM_UPDATE_PICTURES=1 ctest --test-dir build -L gpu
```

### The docs suite

`tests/docs/check_docs.py` holds these pages to the source: a link resolves, a name in backticks exists, a page has its size and its place ([contributing](../../CONTRIBUTING.md)). It also holds the source to the rules that the pages state, a test for each rule. At the end it prints how many lines of code each area has, and each file over 1500 lines and function over sixty. That is only a report, and fails nothing. CTest shows the output of a failed test alone, so run `python3 tests/docs/check_docs.py` to read it.

One thing it cannot check is whether a header compiles alone, as a `.cpp` may bring what the header forgot to include. When you change what a header includes, compile it alone, with the flags of `build/compile_commands.json`.

## Measuring a change

**`vkm bench`** says whether a frame fits in the time you allow it. It packs the game on the shipping engine and plays it at the views that the project's `bench.json` names. For each view it prints the frames per second, the slowest 1% and 0.1% of the frames, the worst frame and the spikes. It fails when a view is over its budget or its frames are unsteady, and when an asset did not load, as the log then says how many. A world drawn without its assets is not the one the budget is for.

```json
{
  "warmupSeconds": 10,
  "seconds": 20,
  "tiers": [{ "tier": "Max", "averageMs": 6.94, "low1Ms": 8.33 }],
  "views": [
    { "name": "spawn" },
    { "name": "night", "position": [-12, 3, 24], "lookAt": [-14, 1.5, 40], "sunElevation": -12 },
    { "name": "harbor", "scene": "scenes/harbor.json" },
    { "name": "walk", "lapSeconds": 40, "path": [
        { "position": [0, 3, -10], "lookAt": [0, 2, 10] },
        { "position": [19, 2, 28], "lookAt": [19, 1.5, 42] } ] }
  ]
}
```

- **A tier** is a graphics quality with its budget: the average frame, and the average of the slowest 1%, in milliseconds. Every view runs at every tier. A budget is what the game promises on the machine it is made for, such as a 144 Hz display's frame on average (6.94 ms) and a 120 Hz one's for the slowest 1% (8.33 ms), not a timing of the machine at hand.
- **A view** is a place to stand and look from, or a path to walk round in `lapSeconds`. One with neither shows the game's own camera, where the game had it when its world came.
- **`scene`** is the scene a view is timed in, from the project's root. A view that names none uses the entry scene. The bench opens it the way a game loads one.
- **`sunElevation`** turns the sun, in degrees. Without it the scene's sun stays.

The game runs as it is played, but in a maximized window (`width` and `height` in the report), with no vsync and no frame cap. The bench sets only the camera, and closes a menu that pauses the game (`UICanvas::pausesGame`), so a view times a world that moves.

A game that a view should find in a state of its own, such as every lamp lit, listens for `BenchViewEvent` (`core/frame/bench_events.h`). It comes with the view's name as each run begins, in that view's world. A later view in the same world finds that state too.

Each run begins behind the loading screen, which stays until the world is ready at the run's tier. So what the tier needs is made before a frame counts. The world is loaded again only for a view in another scene, so a run starts from what the run before it left in the same one. What the game asks of the renderer later is not waited for, so a game that changes an asset in every frame can be timed too. When this wait is longer than the run itself, the log says once how far the world has come.

Then the run warms up. After that every frame counts, also one that carries an upload or a bake. Only the frames that a loading screen covers are left out.

A game may replace the world in the middle of a run, as one does that starts its level again. The bench then opens the view's scene again, and the run goes on there without another warm-up.

**Unsteady** means a spike, or a slowest 1% that averages over 1.5 times the average frame. A spike is a frame that took over twice the median. Both are measured against at least one frame of a fast display (`DISPLAY_FRAME_MS`), because a player sees no difference among frames shorter than that (`isSteady`, `app/runtime/frame_stats.h`).

`logs/bench/` gets a report and a picture of each view. The report also gives, for each job of the frame's work, the most it spent in one frame ([work ahead of need](../core/work-ahead-of-need.md)). That is for you to read, and no budget checks it.

Each run's row also says what the frame thread spent of a frame on average, its waits in present for the display, the GPU and the frame cap left out (`workMs`), what the GPU took for a frame (`gpuMs`), and how long after a frame's input was read its picture was shown (`latencyMs`). The last two are null where nothing timed them. A frame thread that spends less than the GPU takes waits for it; one that spends more sets the pace. `build` says what measured it: the engine's version and commit, and whether the engine ships, profiles and asserts. `missingAssets` counts the assets that were asked for and have not loaded, as the run ended, so the row where it grows is of the view that missed them ([loading an asset](../io/inside.md#loading-an-asset)).

`tests/projects/stress` times its arena as it is and with every count doubled (`scenes/doubled.json`). What the frame thread spends more in the doubled view is work it does per item.

To compare two versions of the engine, measure both on the same machine, one after the other, and more than once.

## Profiling with Tracy

Tracy says where the time goes. With `VKM_PROFILER` on, as it is unless the build type is `Release` ([build definitions](building.md#build-definitions)), the engine marks each frame, each stage on the CPU, and each render pass on the CPU and the GPU. It costs almost nothing until a profiler connects. Run the game, then attach Tracy's window (`modules/tracy/profiler`), or record to a file:

```sh
./build/bin/vkm_runtime tests/projects/stress &
modules/tracy/capture/build/tracy-capture -o run.tracy -a 127.0.0.1 -s 40 -f
modules/tracy/csvexport/build/tracy-csvexport -u run.tracy > cpu.csv
```

The three Tracy programs are not part of the engine's build. Build each once from its folder, with CMake.

When you read a capture, leave out the start-up. Then divide each zone's summed time by the number of `SwapBuffers` zones, which is one a frame. A stage's own count is more than one a frame, because a stage also opens a zone on every tick.

The pool marks each piece of a loop that a worker or the waiting caller runs (`Pool/Piece`), each task (`Pool/Task`) and the caller's wait for the pieces still running (`Pool/Join`), and plots what waking the workers costs (`Pool/HandOff us`), with `VKM_PLATFORM_PROFILER`, which `VKM_PROFILER` turns on.

Engine code reaches Tracy only through `src/engine/base/profiler.h`, and the backend's GPU zones through `src/backend/opengl/gl_profiler.h`. A system's frame entry opens with `PROFILE_SCOPE("<ClassName>")`. A pass opens none, because the loop that runs the passes wraps each of them.
