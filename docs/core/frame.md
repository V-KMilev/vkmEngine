# The frame, step by step

The engine runs a game in frames. Each frame reads what arrived, moves the world on in steps of equal length, and shows the world once. Read this page when you write a system, or when two computers must get the same result.

## The Engine and its frame

`Engine` (`app/engine.h`) runs the main loop. It is in a library that only the programs and the tests link (`vkm_app`), so no game's module reaches it. It holds two things: the services that every system is handed, listed once in `Services` (`core/services.h`), and a list of systems for each stage. `Engine` is no singleton. Each program builds its own, and so does each test (`tests/harness/game.h`).

`Engine::frame` (`app/engine.cpp`) does this, in this order:

1. **It measures the time** since the last frame, and forgets what the last frame's systems made.
2. **It reads what arrived**: the window's events, then the network's packets, then the player's keys and buttons.
3. **It runs again the ticks that a server corrected.** Only the systems that are replayed run in them ([Replay](../net/inside.md#replay)).
4. **It runs the ticks that are due**, none or several. In each, every stage runs its systems' `fixedUpdate`.
5. **It runs the stages once for the frame**, each with its systems' `update`.
6. **It moves to the next scene**, if one was asked for and is whole.
7. **It sends** the other end of a network session what the ticks made.
8. **It shows the picture**, and waits if the frame rate has a cap. A cap never holds a frame behind the loading screen. A frame of a minimized window lasts a refresh of the display at least, because the display does not hold it.
9. **It collects the errors** that were reported, so the next frame can show them.

The events that wait on the bus are delivered just before the Simulation stage, once in each tick and once for the frame ([Events](events.md)).

Four jobs of the loop have one owner each:

- **A project reaches the session in one call**, `Engine::open` (`openProject`, `core/project_boot.h`). It sets the project, the tick rate, the actions, the game that the network session plays and the render settings, before anything ticks.
- **The arrival of a world** belongs to `SceneChange` (`core/frame/arrival/scene_change.h`). From the moment a scene is asked for until it is ready, `SceneChange` says how far it has come and whether the world is covered. The loading screen only draws that. A world is ready when the last of its stages is over (`ArrivalStages`). Each stage waits for what the world held when the stage began, and never for what the world asks for later ([Behind the loading screen](../render/arrival.md)).
- **Work that no frame waits for** has one budget in each frame, `FrameWork` (`core/frame_work.h`). The Engine opens it as the Transform stage begins. Each owner of such work, such as a system, the backend or `SceneChange`, runs its own jobs against what is left of it ([Work ahead of need](work-ahead-of-need.md)).
- **What a game's code may use** of all this is decided by `BehaviorBase` ([Behaviors in a game](../script/using.md#behavior)).

## Stages

Each system runs in exactly one `SystemStage` (`core/system.h`), in a tick and in a frame alike. The stages run in this order. Within one, the systems run one after another, in the order they were added.

| Stage | What belongs in it |
|---|---|
| Input | What acts on the input. The Engine has read the input before any stage runs |
| Simulation | What changes the world: loading, gameplay, animation, physics, the sky, the cameras that follow |
| Transform | What needs the whole world in its new place: world matrices, terrain, the UI, sounds, particles |
| Visibility | What the camera sees |
| Render | The debug shapes and the picture |
| Editor | The editor's own windows |

`setupEngineApp` (`app/engine_app.cpp`) adds the engine's systems, and a program adds its own after them. A system that reads what another makes is added after it. [Systems](../reference/systems.md) lists them all in their order, with what each does and which programs run it.

## The fixed step

`System::fixedUpdate` runs at the project's tick rate, however long the frames are. The clock saves up the time that passes, and runs one tick for each whole step it has saved. A tick takes its step from `ctx.clock.fixedStep()`, and never from the frame.

A long frame saves up only `Config::MAX_FRAME_ACCUMULATOR` seconds. Otherwise one slow frame would owe so many ticks that the next frame is slower still. A networked client ticks a little faster or slower to stay in time with its server. It changes how fast time is saved up, and never the step ([Pacing](../net/inside.md#pacing)).

**Between two ticks.** A frame falls between ticks. So before the frame's stages run, every moving body is carried on from its last tick, as the next step would carry it, and what an `Animation` moves takes its pose of that moment. After them both are put back ([Drawn between ticks](../physics/inside.md#drawn-between-ticks)).

**When ticks wait.** Two things hold the ticks back, and the clock then stops for the world (`Clock::setWorldWaiting`):

- **Something a body could touch is still loading.** While the mesh of a collider or of a water is not there yet, no tick runs (`ticksWait`). Otherwise a body would fall through a floor that has not arrived. One that cannot be read ends the wait too, as a collider with no mesh. A collider whose mesh changes in every frame lets a tick run between two builds of its triangles.
- **Nobody would see the world play.** The renderer's programs are still being built at startup (`RenderReadiness::compiling`), or the splash or the loading screen hides a world that was never seen (`SceneChange::waitsToBeSeen`). Such a world first runs one frame, as its loading waits for what its behaviors ask for. Then it stands still until the screen begins to lift, so a level begins alike on a slow and on a fast computer. This holds only a world of this computer's own. In a network session the world is the server's, which does not wait.

The loading screen stays until the world has ticked. When the world's time stands still, so that no tick runs, the screen stays until its behaviors could start.

## Determinism

A client runs again the ticks that the server disagreed with, and must end where the server did. So a tick never lets the machine or the order of a container decide anything:

- **Simulated state moves on in `fixedUpdate`, by `ctx.clock.fixedStep()`.** It never uses the frame's time or the clock on the wall.
- **The order is by entity slot,** the number of the entity's place in the scene. Contacts, joints, behaviors and characters run in that order, never in the order of a hash map, of pointers or of threads.
- **A random number that reaches simulated state comes from a generator that the state owns and seeds.** `Math::Random::rng()` belongs to each thread and is seeded from the clock. It is right for the pitch of a sound, and wrong for anything that is replayed.
- **One statement draws one random number.** Each compiler picks the order in which a call's arguments run, so `glm::vec3(rng.nextFloat(), rng.nextFloat(), ...)` makes another world in another build. The docs suite checks this.

## FrameContext

Every system receives a `FrameContext` (`core/frame_context.h`). It holds two kinds of things:

- **References are the engine's services.** They are valid for the whole session.
- **Pointers are what this frame's systems made**, such as the list of what the camera sees, the poses of the rigs or the UI's draw list. Each is null until the system that makes it has run in this frame, and stays null in a program without that system. So a server has neither `visibility` nor `terrain`.

Three pointers are services after all: `debug`, `uploads` and `presents`. They are null in a program that has none, such as the server.

In a tick the frame's pointers are null, as the stages have not run yet. Only `poses` is set there, by `SkeletalAnimationSystem`'s own `fixedUpdate`, for the systems after it.

**A system that makes a product publishes it on every way out**, the empty ones too. The Engine clears them all as each frame begins (`FrameContext::clearProducts`). So a system that forgets leaves a null, and not the answer of the last frame.

Time comes from the clock:

| Call | What it gives |
|---|---|
| `deltaTime()` | The real seconds of this frame. What must run while the game is paused reads this |
| `simDelta()` | The seconds that the game lives through: scaled by slow motion, and 0 while it is paused |
| `fixedStep()` | The length of a tick |
| `simTime()` | The seconds that this computer has simulated so far. What must look alike at every end of a network game goes by `worldTime(ctx.net, ctx.clock)` |

While an editor or a test steps a paused world, `deltaTime()` gives the length of the steps asked for, also while the world waits, so everything moves together.

What the last frame's time went to is in `FrameContext::times` (`core/frame/frame_times.h`): what the frame thread spent before the picture was shown and how long it then waited, what the GPU took for a frame, and [the latency](#from-input-to-picture). The bench reports them ([measuring a change](../tools/testing.md#measuring-a-change)), and a game can show them.

Limits that the whole engine shares stand with their subject, in the namespace `Config` (`system/render/render_limits.h`, `io/project/project.h`, `io/project/tick_rate.h`). A system's own constants are its `static constexpr` members.

## From input to picture

The latency is the time from when a frame's input was read to when its picture is shown. Every wait is in it: for the GPU, for the frames before it and, with vsync, for the display.

**With vsync on, it is about two refreshes** in a game that keeps up with the display, 33 ms at 60 Hz. The driver keeps a finished picture until the next refresh begins, and lets the game start on the next frame meanwhile. So each picture waits behind the one before it. The engine leaves that queue alone. With it, a frame that needs more than one refresh is still shown in time, and without it the picture before such a frame would show twice. A player who wants a shorter latency turns vsync off.

**The GPU tells when a picture is shown**: as it goes on past the frame's swap (`GLFrameTimes`). With vsync that is so only on a driver whose GPU waits there for the display. So the backend watches the swaps for a second first. There is no latency where the GPU runs on, or while its work nearly fills the refresh, as it then waits too little to tell.
