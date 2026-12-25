# Scripting

The rules of your game are C++ code that you write and the engine runs. This part runs that code, and loads it again while the editor is open. Read this page before you write your first behavior, or before you change how the engine runs them.

## The ideas

- **A behavior** is a C++ class that says what an entity does: a door that opens, a lamp that flickers. You derive it from `Behavior<T>` and attach it to an entity, next to its components.
- **A hook** is a function of a behavior that the engine calls at a set moment: when it starts, in each tick, in each frame, when its entity touches something, when it goes. You write only the hooks you need.
- **Two clocks run.** Game time drives `onFixedUpdate` and `onUpdate`, and stops when the game is paused. Real time drives `onRealtimeUpdate`, which always runs, for menus.
- **Fields** are the values a designer tunes, such as a speed or a sound. You list them below the class. The editor then shows them, scenes save them, and copies keep them.
- **The base class is your way to the engine.** From a behavior you ask for input, components, sounds, physics queries, other behaviors and the network by plain calls, such as `pressed("Jump")`.
- **Some requests wait.** Destroying an entity waits until every behavior has run. Loading another scene waits at least for the end of the frame. So a behavior can safely end itself.
- **The gameplay module** is the library your code is built into. The editor, the runtime and the server load the same one, so your game runs the same code in each.
- **A hot reload** swaps that library while the editor stays open. Behaviors are made again from their fields and start again. Anything else they held is gone.

## How a behavior runs

In the first frame that its world plays, a behavior gets `onStart`. From then on, each tick first reports the contacts of the tick before, and then calls `onFixedUpdate`. Physics comes after in the same tick, so a push you give a body moves it at once.

Once the ticks of a frame are done, `onUpdate` runs if game time moved, and then `onRealtimeUpdate`. Move things in a tick, and use `onUpdate` for what only the eye sees, such as a label or a camera.

When the entity is destroyed, or the scene ends, the behavior gets `onDestroy`.

An exception that leaves a hook is caught and reported, and that behavior is turned off. The game goes on without it.

In the editor, behaviors run only while you play. A scene that is only open runs no code of yours.

## What it talks to

- **[ecs](ecs.md)** holds the entities. A behavior lives on one, in its `ScriptComponent`.
- **[input](input.md)** gives a tick the player's actions.
- **[physics](physics.md)** tells a behavior what it touched, and answers its queries.
- **[net](net.md)** says which computer decides about an entity, so that one behavior works alone and in a network game.
- **[core](core.md)** gives the clock, the events and the change of scene.
- **[io](io.md)** saves a behavior's fields with the scene.
- **[editor](editor.md)** shows the fields, and reloads the module after a build.

## Go deeper

| To | Read |
|---|---|
| Write a behavior: its fields, its calls, pause, work beside the frame, reload | [Behaviors in a game](script/using.md) |
| Choose where to keep health, a score or a best time | [Where a value lives](script/using.md#where-a-value-lives) |
| Do one common thing in a few lines, such as a jump, a pick-up or a pause menu | [Recipes](recipes.md) |
| Change how behaviors run, or how the module is loaded and let go | [Inside scripting](script/inside.md) |
| Build the module | [Building](tools/building.md#build-and-run) |

## Where the code is

- `src/engine/system/script/` holds it all. Open `behavior_base.h` first: every hook and every call a behavior can make is there, each with a comment. `behavior_system.h` runs the hooks, and `behavior_api.h` is the header a behavior includes, beside the components it names.
- `src/engine/system/script/module/` loads the gameplay module. `module_entry.h` is what a module has to define, and `script_module.h` loads and reloads it.
- `templates/default/src/game.h` is a small behavior to start from, `examples/light_the_town/src/` holds a whole game's, and `examples/paintball/src/` an online one's.
