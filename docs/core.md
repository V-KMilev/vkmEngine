# Core

This part runs the game, frame after frame, and holds what every other part stands on. Every system of the engine is handed the same set of things to work with, and they come from here. Read this page before you write a system, or when you want to know in what order things happen.

## The ideas

- **A frame** is one pass through the whole engine. It reads the input, moves the world on, and shows the world once.
- **A tick** is a step of the world's own time, and always has the same length. The project says how many run in a second. Gameplay and physics run in ticks, so a slow computer and a fast one get the same result.
- **A system** (`System`) does one job for the whole world, such as physics or sound. It has one function that runs in each tick, `fixedUpdate`, and one that runs in each frame, `update`.
- **A stage** says when in a frame a system runs. There are six, and they always run in the same order.
- **The frame context** (`FrameContext`) is what every system is handed. It holds the engine's services, such as the scene, the assets, the clock and the input, and what earlier systems made in this frame. Systems do not call each other. They pass things on through it.
- **The clock** (`Clock`) knows three times: how long this frame was, how much of that the game lives through, and the length of a tick. The second is zero while the game is paused.
- **An event** is a message that any code can send and any code can hear, through the event bus (`EventBus`). The sender does not know who listens.
- **The thread pool** has the other cores of the processor work too. A system splits a long loop over them, and files are read there while the game goes on. The frame itself runs on one thread.
- **Work ahead of need** is work that no frame waits for, such as sending a texture to the graphics card. It gets a small share of each frame (`FrameWork`), so the picture does not stop for it.
- **The layers** put the source folders in an order. A folder uses only itself and the folders below it, and a test holds that.

## A frame

A frame begins with what arrived since the last one: the window's events, the network's packets, then the player's keys and buttons.

Then come the ticks that are due. A fast computer draws several frames for each tick, so most of its frames run none. A slow one may run several ticks in one frame. In each tick, the systems that move the world run in order: gameplay, then animation, then physics.

Then the frame itself runs once, stage by stage. The systems work out where everything stands in the world, place the sounds, find what the camera sees, and draw it. A frame mostly falls between two ticks, so a moving body is drawn where it would be by now, and then put back.

In your game's code the tick is `onFixedUpdate` and the frame is `onUpdate`. Change the world in the first, and what is only looked at in the second.

At the end of the frame the game may move to another scene. So the world is never replaced while a system works on it.

## What it talks to

- **[script](script.md)** hands a game's behaviors the part of the frame context that a game may use.
- **[ecs](ecs.md)** holds the scene, which nearly every system works on.
- **[input](input.md)** is read once before the ticks, and gives each tick its command.
- **[net](net.md)** has its own steps at the beginning and the end of each frame, and around each tick.
- **[resource](resource.md)** and **[io](io.md)** load the next scene while the old one still runs.
- **[ui](ui.md)** draws the loading screen while this part brings the next scene in.
- **[editor](editor.md)** tells the systems, through `HostChrome`, where the scene is drawn and which input its own windows take.
- **[app](app.md)** has the main loop, and each program adds its systems to it.
- **[modules](modules.md)** has vkmPlatform, with the window and the thread pool, and vkmLog, with the log and the asserts.

## Go deeper

| To | Read |
|---|---|
| Know exactly what a frame does, and what a system is handed | [The frame, step by step](core/frame.md) |
| See which system runs before which | [Systems](reference/systems.md) |
| Send and hear events, in a game or in the engine | [Events](core/events.md) |
| Split a loop over the cores, or do work beside the frame | [Threads](core/threading.md) |
| Learn the engine's rules: the layers, where new code goes, how errors are handled | [The engine's architecture](core/architecture.md) |
| Add a system | [Add a system](recipes/add-a-system.md) |
| Add work that no frame waits for | [Work ahead of need](core/work-ahead-of-need.md), [the jobs there are](reference/jobs.md), [Add a job](recipes/add-a-job.md) |
| Draw lines in the world to see what your code does | [Debug drawing](render/using.md#debug-drawing) |

## Where the code is

- `src/engine/core/` holds what a system is handed. Open `system.h` first, then `frame_context.h`, `services.h` and `clock.h`. The main loop that uses them is `app/engine.cpp`.
- `src/engine/core/frame/` holds what the systems of one frame hand each other.
- `src/engine/core/frame/arrival/` holds how a world comes in: `scene_change.h` moves the game to another scene, and `arrival_stages.h` says when the new world is ready.
- `src/engine/base/` is the foundation, and uses nothing else of the engine: `event/event_bus.h`, the math, the containers, and the reflection that lets a struct list its fields.
- `src/engine/debug/` draws lines in the world (`draw/debug_draw.h`) and collects the errors that a session shows (`error/engine_error_log.h`).
