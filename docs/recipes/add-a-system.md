# Add a system

A system does one job for the whole world, in every frame or in every tick. The engine's physics and its sound are systems, and so is the camera that follows a player. Use this recipe to add one to the engine. Work for one kind of entity in one game is a [behavior](../script/using.md#behavior).

The example is `FollowCameraSystem`, the smallest whole one: `src/engine/system/camera/`.

**1. Choose when it runs.** What the game decides by, such as positions, speed and health, changes in a tick: override `fixedUpdate`, and move things by `ctx.clock.fixedStep()`. What only shows the world or prepares the picture runs in a frame: override `update`.

Then choose its stage. The stages run in the order of `SystemStage` (`src/engine/core/system.h`), and the systems within one run in the order they were added. [The list of systems](../reference/systems.md) shows them all. Your system comes after those whose results it reads.

**2. Write it.** It gets a folder in `src/engine/system/`, and a class that derives from `System`:

<!-- snippet: ../../src/engine/system/camera/follow_camera_system.cpp -->
```cpp
    if (ctx.clock.isSimulationStill()) return;
    ctx.scene.forEach<FollowCamera, Camera, Transform>(
        [&](EntityId, FollowCamera& follow, const Camera& lens, Transform& pose) {
            place(ctx, follow, lens, pose);
        }
    );
```

- **Everything comes from `FrameContext`:** the scene, the clock, the input, the assets, and what earlier systems made in this frame. A system uses no globals.
- **What it makes for others** goes on `FrameContext` too, as a pointer that is null until the system has run.
- **The class comment says what it does and why it runs in that stage.** Its first sentence becomes the system's row in the list.

**3. Add it to the engine.** One line in `setupEngineApp` (`app/engine_app.cpp`), in its place among the others of its stage. Say why there, when the order matters:

<!-- snippet: ../../app/engine_app.cpp -->
```cpp
    engine.addSystem<Engine::FollowCameraSystem>(Engine::SystemStage::Simulation);
```

A system whose work only a picture shows goes inside `if (shows != Shows::Nothing)`, so that a server runs without it. New files need no change to CMake.

**4. Think of a network game.** A client that guessed wrong runs some ticks again. Only systems whose `isReplayed()` answers true run in them. Answer true only when running a tick twice gives what running it once gives. Sounds and events must not come twice ([Replay](../net/inside.md#replay)).

**5. Check.** A few things are left:

- **Write a test** that drives the system through `World` or `Game` ([Add a test](add-a-test.md)). `tests/camera/follow.cpp` tests this one.
- **Name the folder on a page.** Each folder of `src/engine/system/` is on the page of the part it belongs to, under "Where the code is", and the docs suite asks for it.
- **Make the lists again:** `python3 tests/docs/reference.py`.
- **When its work is too much for one frame,** split it into pieces ([Add a job](add-a-job.md)), or let the thread pool help ([Threading](../core/threading.md)).
