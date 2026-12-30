# vkmEngine

This is vkmEngine, a game engine. It gives a game its window, picture, sound, physics and network play, so the game's own code holds only what is special about that game. A game is a project: a folder with its scenes, its art and its C++ code. The editor makes the project, and the engine's programs play it.

```
 YOUR PROJECT              LOADED                       EVERY FRAME
                                                        +------------------------------------------------+
 scenes, prefabs --------> io --------> the world ----> |  input       what the player presses           |
 art ------> pipeline ---> resource --> its assets ---> |  weather, script, animation, physics, water    |
 C++ code ---------------> script ----> behaviors ----> |              the world moves on, in equal steps|
                                                        |  ecs, terrain, ui, audio, particle             |
 other players <---------> net <----------------------> |              made ready for the eye and the ear|
                                                        |  render      the picture                       |
                                                        +------------------------------------------------+
```

A frame runs from top to bottom. The world moves on in **ticks**, steps of equal length, so a slow computer and a server get the same result as a fast one. One frame may run no tick or several. The rest of the frame runs once and shows where the world stands. [The full order](reference/systems.md) lists every system.

| Part | What it does |
|---|---|
| [ecs](ecs.md) | Holds the world: a scene of entities, and the components that say what each one is |
| [script](script.md) | Runs your gameplay code, in classes called behaviors, and loads it again while the editor is open |
| [input](input.md) | Turns keys and buttons into named actions, such as Jump |
| [physics](physics.md) | Moves bodies, finds what touches, and walks characters |
| [animation](animation.md) | Moves things along keyframes, and plays clips on characters |
| [audio](audio.md) | Plays sounds in the world, with walls and rooms changing them |
| [ui](ui.md) | Draws the game's menus and readouts, and the loading screen |
| [particle](particle.md) | Fire, smoke, sparks and trails |
| [terrain](terrain.md) | Ground you sculpt and paint, and the plants on it |
| [water](water.md) | Seas, rivers and pools, and what floats on them |
| [weather](weather.md) | The clouds, the fog, the rain, the snow, the ice and the wind over the scene, and how the weather turns from one into another |
| [render](render.md) | Draws the world: cameras, light, shadows, sky and effects |
| [net](net.md) | Lets people play together through a server |
| [resource](resource.md) | Keeps the loaded meshes, textures, sounds and other assets |
| [io](io.md) | Reads and writes projects, scenes and prefabs, and finds assets by name |
| [pipeline](pipeline.md) | Turns art files into the form a game loads |
| [core](core.md) | Runs the frame, and holds the rules that all of the engine keeps |
| [app](app.md) | The four programs: the editor, the runtime that plays a game, the server, and the cook that prepares its art |
| [editor](editor.md) | The editor itself |
| [tools](tools.md) | The `vkm` command, the build and the tests |
| [modules](modules.md) | The engine's own libraries, and the ones from others |

Each part is a folder of the source, and its page says which. Read the page of the part you need, then follow its links as deep as your task goes.

- **To make a game**, start with [getting started](getting-started.md). [Features](features.md) lists what the engine can do.
- **To work on the engine**, start with [contributing](../CONTRIBUTING.md), then [core](core.md).
- **To do one task**, look in the [recipes](recipes.md). Some are for a game, and some for the engine.
- **To look something up**, there are lists of the [components](reference/components.md), the [settings](reference/settings.md), the [values of a material](reference/materials.md), the [systems](reference/systems.md) and the [jobs](reference/jobs.md), and an [API reference](https://vkmengine.com/docs/reference/) of the classes that a game's code can use.
