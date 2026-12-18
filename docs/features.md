# Features

What the engine can do, area by area, one line for each feature. A limit follows its feature after a dash. The pages linked under each title say how to use it.

## Rendering

[Rendering](render/using.md), [lighting](render/lighting.md)

- **Physically based materials** (PBR): opaque, cut-out, transparent and unlit; maps for color, normals, metal, roughness, occlusion and emission, laid on the mesh or repeated by the meter.
- **Special surfaces**: a clear coat, cloth, skin and leaves that light shines through, glass, faces with two sides.
- **Layered materials**: up to four, blended by a map - built in code, never saved.
- **Smooth edges** by multisampling (MSAA) up to 8x, and steady highlights - no temporal antialiasing.
- **Exposure and tonemapping**: ACES or Hable; auto-exposure, off by default.
- **Bloom** and **color grading** from an image strip the project authors.
- **Render scale**, enlarged along edges and sharpened; the UI stays sharp.
- **Quality tiers**, Performance to Max, over the project's settings.
- **Screen-space reflections** on near-mirror surfaces, full or half resolution.
- **Decals**, many colors from one material - color only, no normals or roughness.
- **Outlines** around chosen meshes, through walls if asked.
- **Cameras**, perspective or orthographic - one view a frame, no split screen.
- **A follow camera** that turns around a character and stays in front of walls, with no code.
- **First-person play**: a body seen only by its shadow, and arms and a weapon with a field of view of their own.
- **Levels of detail** that fade into each other, and meshes out of view left out.
- **Occlusion culling** on the graphics card, off by default.
- **Debug drawing** of lines and shapes, which a shipped game leaves out, and **debug views** (wireframe, lighting only, normals, ...).
- **Screenshots** to PNG, or raw frames down a pipe.

## Lighting and shadows

[Lighting](render/lighting.md)

- **Lights**: suns, lamps and spots, with a size and a flicker - 256 in a frame, and past them the farthest are left out.
- **Live shadows** - from one sun, two lamps, and six spots, or two beside a sun.
- **Baked shadows** of lamps, the sun and the sky, for what never moves, made as the level loads - up to four reaching one place, nothing saved.
- **Ambient occlusion** in corners and creases.
- **Procedural sky** with day, night, moon and stars, and far things that fade into the air; or an HDR image.
- **Light from the sky** on every surface, worked out again as the sky changes.
- **Reflection probes** for rooms, made again when their light changes - up to 32.
- **An irradiance volume** for light that bounces indoors - one a scene.
- **Volumetric fog** lit by every light through its shadow, off by default.

## Particles

[Particles](particle.md)

- **Particles** from points, spheres, cones, boxes and discs, by rate, distance or burst - no shadows, unseen by probes.
- **Motion**: gravity, drag, turbulence and the emitter's own speed; size and color change over a life.
- **Additive, lit and distorting** particles; billboards, stretched cards and trails.
- **Flipbooks**, normal-mapped smoke, soft edges, half-resolution smoke where it piles up.
- **Collision** with bodies, an **emitter light**, and effects that remove themselves when spent.

## Water

[Water](water.md)

- **Any mesh is water** - a pond, a river, a pool or the sea - and a scene with none pays nothing for it.
- **Waves** of an ocean, ripples, foam on crests and shores, and calm water where you want it - water with waves lies level and casts no shadow.
- **Flow** along a mesh, for rivers.
- **The height of the water** for your code, the same on a server, and bodies that **float**.

## Terrain

[Terrain](terrain.md)

- **A grid of heights**, drawn coarser with distance - 33 to 1025 points a side.
- **Four painted layers** and up to eight layers of **plants**, the same on every computer.
- **Collides as drawn**, takes baked light, and is edited by brushes in the editor or at runtime.

## Physics

[Physics](physics/using.md)

- **Bodies**, dynamic, kinematic or static, with box, capsule, mesh and terrain colliders - a mesh never meets a mesh.
- **The same result every time**, bit for bit, on any number of threads.
- **Triggers**, collision layers, contact events, and bodies at rest that cost next to nothing.
- **Joints** at a point or a distance, which can hold an angle like a muscle - no limits or motors.
- **Ragdolls** from a rig - no joint angle limits.
- **Character controller**: slopes, steps, jumps, crouching, climbing, knockback, riding moving ground.
- **Queries**: rays, sphere casts, overlaps.
- **Smooth motion** at any frame rate, as bodies are drawn between ticks.

## Animation

[Animation](animation/using.md)

- **Keyframe tracks** for position, rotation and scale, with easing.
- **Clips on a skeleton**, with crossfades - two clips at a time.
- **Clips by speed**: idle, walk and run chosen by one call.
- **Bones turned from code**, **markers** that fire events, and **bone sockets** for held things.
- **A ragdoll** that takes over the pose.

## Audio

[Audio](audio/using.md)

- **Sounds** from wav, mp3 and flac - decoded whole, no streaming.
- **Sources and a listener**, positioned with rolloff, or flat for music.
- **One-shots** with no entity, with pitch and volume variation.
- **The player's master volume**, set from a game's menu and kept between runs.
- **Walls that dampen and rooms that echo**, from the world's colliders - one reverb, the listener's room.
- **Priorities**, stops that never click, and a silent run with no device - 128 voices by default.

## Input

[Input](input.md)

- **Named actions** listed in the project, read by name - keyboard and mouse only.
- **Axes**, rebinding kept per player, typed text, cursor modes.
- **A command for each tick** that loses no press - 32 actions.
- **Movement relative to the camera**.

## Networking

[Networking](net/using.md)

- **Dedicated server** that clients join, up to the project's seats - packets neither encrypted nor signed.
- **One code path**: the same behaviors run offline, with one player, and online.
- **Snapshots** that send only what changed; a player can join late.
- **Prediction**: your own character, and what it pushes, answer at once, and corrections are smooth. Everything else is drawn between snapshots.
- **Lag compensation**, so a hit counts where the shooter saw it - the players' own entities only.
- **Messages** that are sent until they arrive - from a client to the server only.
- **Spawns** for everyone, scene changes, and a refused join that says why.

## Scripting

[Scripting](script/using.md)

- **Behaviors**: C++ classes on entities, with start, update, tick, collision and destroy hooks.
- **Fields** that are saved, shown in the Inspector and kept across a reload.
- **Hot reload** of your code - in the editor only.
- **Time control**: pause, step and time scale.
- **Events** between behaviors, and timers.

## UI

[UI](ui/using.md)

- **Canvases** that fit any window, with anchors, stacks, clipping and scrolling.
- **Images, shapes and text**, sharp over a wide range of sizes - Latin-1 characters and a few marks.
- **Buttons, sliders, toggles and choices**, with styles.
- **Menus that pause** the game, free the cursor and hide the HUD under them.
- **World to screen** and back, for names over heads.
- **Typed text** for your own fields - no ready text field.
- **Splash and loading screen**, with the project's own logos.

## World and files

[ECS](ecs.md), [IO](io/using.md), [resources](resource/using.md)

- **Entities and components**: any plain struct is a component; entities have parents and children.
- **Hiding** an entity with everything below it, out of sight and hearing - it still collides and runs.
- **Equal steps** of the world at the project's tick rate, whatever the frame rate.
- **Scene files** in JSON, and **prefabs** that each instance can change - no prefab in a prefab.
- **Assets named by their file**, prepared once for fast loading, and loaded again in the editor when the file changes.
- **Model import** from glTF, GLB, FBX and OBJ, with rigs and clips - one rig a file, no morph targets.
- **Image import** from jpg, png, tga, bmp and hdr, compressed for the graphics card.
- **Coarser meshes** for the distance made from a mesh, and **lightmap coordinates** for the meshes that baked light falls on, made while you work.
- **Player files** for settings and saves.

## The editor

[Editor](editor/using.md)

- **Scenes and projects**: new, open, save, recent projects, a start screen of examples.
- **The Inspector**, with a card for every component and behavior; edits of many entities at once; undo and redo.
- **The view**: a gizmo, snapping, orthographic views, a grid, any camera of the scene.
- **Play in the editor**: play, pause, step, eject, and Stop restores the scene.
- **The Assets window**, with pictures, import, drag and drop, and a rename or move that every file follows.
- **Asset windows** for meshes, materials, textures and clips.
- **Prefabs**: save, apply, revert, unpack.
- **Terrain brushes**, an animation timeline, render and project settings.
- **Build and package** from the editor; new code loads when a build is done.
- **Crash recovery** of unsaved changes.

## Tools and platforms

[Getting started](getting-started.md), [building](tools/building.md)

- **`vkm`**: one command from `new` to `package`.
- **Packaged games** on a shipping engine, with debug symbols kept beside them.
- **Pinned toolchain**: the compiler, CMake and Ninja fetched on the first build.
- **Installers** for Linux and Windows, and an SDK archive.
- **Examples** to start a game from, each copied by `vkm new -t`: Light the Town, one player over two levels, and Paintball, two to four players online.
- **Linux and Windows**, x86-64, GCC or Clang.
- **OpenGL 4.5** - the only backend.
- **A 60 Hz display** is the slowest that the engine is made for. Work that can wait takes a share of each refresh ([work ahead of need](core/work-ahead-of-need.md)).
- **8 GiB of memory** is the least that the editor is made for ([undo and redo](editor/worlds-and-undo.md#undo-and-redo)).
- **A server and a cook with no window**, a clean exit on a signal, and a crash report.
- **Tracy profiling**, sanitizer builds, and test suites that need no GPU.
