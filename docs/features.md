# Features

What the engine can do, area by area, one line for each feature. A limit follows its feature after a dash. The pages linked under each title say how to use it.

## Rendering

[Rendering](render/using.md), [lighting](render/lighting.md)

- **Physically based materials** (PBR): opaque, cut-out, transparent and unlit; maps for color, normals, metal, roughness, occlusion and emission, laid on the mesh or repeated by the meter.
- **Special surfaces**: a clear coat, cloth, skin and leaves that light shines through, glass, faces with two sides.
- **Layered materials**: up to four, blended by a map - built in code, never saved.
- **A color for each mesh**, which multiplies its material's, so one material serves things of every color.
- **Smooth edges** by multisampling (MSAA) up to 8x, and steady highlights - no temporal antialiasing.
- **Exposure and tonemapping**: ACES or Hable; auto-exposure, off by default.
- **Bloom** and **color grading** from an image strip the project authors.
- **Render scale**, enlarged along edges and sharpened; the UI stays sharp.
- **Quality tiers**, Performance to Max, over the project's settings.
- **Screen-space reflections** on near-mirror surfaces, full or half resolution.
- **Decals** that lay a material's color, roughness, metal and normal map on opaque and see-through surfaces alike, many colors from one material, on scenery or on what moves.
- **Outlines** around chosen meshes, through walls if asked.
- **Cameras**, perspective, with a zoom that your code sets, as to aim, or orthographic - one view a frame, no split screen.
- **A follow camera** that turns around a character and stays in front of walls, with no code. A post that only passes does not yank it, it eases back out from rest, it glides over the steps and landings of the character it follows, it leaves that figure out where a wall pushes it onto it, and it can glide in from where it stands.
- **The player's field of view**, set from a game's menu and kept between runs.
- **First-person play**: a body seen only by its shadow, and arms and a weapon with a field of view of their own, which shade one another.
- **Levels of detail** that fade into each other, and meshes out of view left out.
- **Occlusion culling** on the graphics card, off by default.
- **Debug drawing** of lines and shapes, which a shipped game leaves out, and **debug views** (wireframe, lighting only, normals, ...).
- **Screenshots** to PNG, or raw frames down a pipe.

## Lighting and shadows

[Lighting](render/lighting.md)

- **Lights**: suns, lamps and spots, with a size and a flicker - 256 in a frame, the suns first, then the baked ones and then the nearest.
- **Live shadows** - from one sun, two lamps, and six spots, or two beside a sun.
- **Baked shadows** of lamps, the sun and the sky, for what never moves, made as the level loads - up to four reaching one place, nothing saved.
- **Ambient occlusion** in corners and creases.
- **Procedural sky** with day, night, moon and stars, and far things that fade into the air; or an HDR image.
- **Light from the sky** on every surface, worked out again as the sky changes.
- **Reflection probes** for rooms, made again when their light changes - up to 32.
- **An irradiance volume** for light that bounces indoors - one a scene.

## Particles

[Particles](particle.md)

- **Particles** from points, spheres, cones, boxes and discs, by rate, distance or burst - no shadows, unseen by probes.
- **Motion**: gravity, drag, turbulence and the emitter's own speed; size and color change over a life.
- **Additive, lit and distorting** particles; billboards, stretched cards and trails.
- **Flipbooks**, normal-mapped smoke, soft edges, half-resolution smoke where it piles up.
- **Collision** with bodies, an **emitter light**, and effects that remove themselves when spent.
- **Ready-made effects**: a campfire, a torch, a plume of smoke and an explosion, from the editor's Create.

## Water

[Water](water.md)

- **Any mesh is water** - a pond, a river, a pool or the sea - and a scene with none pays nothing for it.
- **Waves** of an ocean, ripples, foam on crests and shores, calm water where you want it, and a surge that your code sends - water with waves lies level and casts no shadow.
- **Flow** along a mesh, for rivers.
- **The height of the water** for your code, the same on a server, and bodies that **float**.

## Weather

[Weather](weather.md)

- **One weather for the scene**, which a game changes in one line, by its name or its values, which glides from one to the next or is there at once, and which the server of a network game decides for all - a scene without any pays nothing for it.
- **A weather that changes by itself**, every few minutes, by the chance that you give each of the ready-made ones.
- **The weather at a place** for your code: whether rain or snow falls there or a roof keeps it off, the wind with its gusts, and how wet or white the ground is.
- **Events** for your code as the weather begins to change and as lightning strikes.
- **Clouds** that drift, redden with the sun and lay their shadows on the ground, from a few in a blue sky to a closed gray cover - over the procedural sky, and seen from below.
- **A rainbow** opposite a low sun, in a light shower and after a rain.
- **Fog**, from a mist to one in which you see 15 meters, lit by the sky and by every light through its shadow, low over the ground or high, in the color you give it, and whirled up by a gale, so a sandstorm too - out of houses, unless you let it in.
- **Rain**, from a drizzle to a hurricane's: drops that slant with the wind and glint before the lamps, splashes, spray, roofs that drip, and ground that darkens, fills with puddles and dries again - dry under a roof, but not under figures and plants.
- **Snow**, from a few flakes to a blizzard: it whitens what faces up, in patches first, lies up to a meter deep, drifts, and melts again - nobody sinks in.
- **Tracks** in the snow of whatever moves through it, feet and wheels alike, which new snow fills - each player sees those made near them.
- **Ice** that closes still water, carries who walks there, and thaws again.
- **Storms**: lightning that lights the clouds, the streets and the rain, with bolts behind the scenery and thunder that comes later - a flash casts no shadows.
- **The sound of the weather**, duller indoors: rain from single drops to a roar, which drums on the roof over you, wind with its gusts, thunder near and far, and steps in snow - one set of recordings, or your own instead.
- **Wind** with gusts that roll over the ground: it bends grass, shrubs and trees with their shadows, and carries smoke and sparks - baked light shows them in still air.

## Terrain

[Terrain](terrain.md)

- **A grid of heights**, drawn coarser with distance - 33 to 1025 points a side.
- **Four painted layers** and up to eight layers of **plants**, the same on every computer.
- **The layer painted at a point**, so the ground's sound underfoot is the layer's.
- **Collides as drawn**, takes baked light, and is edited by brushes in the editor or at runtime.

## Physics

[Physics](physics/using.md)

- **Bodies**, dynamic, kinematic or static, with box, capsule, mesh and terrain colliders - a mesh never meets a mesh, and gravity is at most about 3 g.
- **The same result every time**, bit for bit, on any number of threads.
- **Triggers**, collision layers, contact events, and bodies at rest that cost next to nothing.
- **Belts**: a body whose surface runs along itself, as a conveyor's or a moving walkway's, carries what lies on it, a character too.
- **Joints** at a point or a distance, which can hold an angle like a muscle - no limits or motors.
- **Ragdolls** from a rig - no joint angle limits.
- **Character controller**: slopes and low edges walked at full speed, steps, jumps, crouching, lying prone, slides and shoves, each a move the game turns on or off, coasting on a slide's or a shove's speed, climbing, riding moving ground, and what it stands on, at every end of a network game. A first-person eye goes smoothly down and up with it.
- **Queries**: rays, sphere casts, overlaps.
- **Smooth motion** at any frame rate, as bodies are drawn between ticks.

## Animation

[Animation](animation/using.md)

- **Keyframe tracks** for position, rotation and scale, with easing.
- **Clips on a skeleton**, with crossfades that start from the pose shown, so a change in the middle of one never jumps - two clips at a time.
- **Clips by speed**: idle, walk and run chosen by one call, played at the pace that keeps the feet on the ground, with a set of clips for each stance, such as crouched or prone.
- **A pose laid over any clip**, such as the arms round a rifle at a run, with one call.
- **Bones turned from code**, or aimed along a direction, **markers** that fire events, and **bone sockets** for held things.
- **A ragdoll** that takes over the pose.

## Audio

[Audio](audio/using.md)

- **Sounds** from wav, mp3 and flac - decoded whole, no streaming.
- **Sources and a listener**, positioned with rolloff, or flat for music.
- **One-shots** with no entity, at a place or flat, as a menu's click, with pitch and volume variation.
- **Footsteps and landings** that sound like the ground they fall on, or the snow on it, with no code.
- **The player's volumes**: the master one, and one for each of the game's buses under it, such as the music's, set from a game's menu and kept between runs.
- **Walls that dampen and rooms that echo**, from the world's colliders - one reverb, the listener's room.
- **Priorities**, stops that never click, and a silent run with no device - 128 voices by default.

## Input

[Input](input.md)

- **Named actions** listed in the project, read by name - keyboard and mouse only.
- **Axes**, rebinding on the next press, typed text, cursor modes.
- **The player's keys, mouse sensitivity and inverted look**, kept between runs.
- **A command for each tick** that loses no press - 32 actions.
- **Movement relative to the camera**.

## Networking

[Networking](net/using.md)

- **Dedicated server** that clients join, up to the project's seats - packets neither encrypted nor signed.
- **Hosting from the game's menu**, which starts the game's own server beside it and joins it - not in the editor's Play.
- **Joining by name or numbers**, and the frame never waits while a name is looked up.
- **One code path**: the same behaviors run offline, with one player, and online.
- **Snapshots** that send only what changed; a player can join late.
- **Prediction**: your own character, what it pushes, and the components that the game marks as predicted, such as its ammo, answer at once, and corrections are smooth. Everything else is drawn between snapshots.
- **Lag compensation**, so a hit counts where the shooter saw it - the players' own entities only.
- **Messages** that are sent until they arrive - from a client to the server only.
- **Spawns** for everyone, a respawn that every end draws as a cut, scene changes, and a refused join that says why.
- **Another entity to drive** during play, as a kart that a player enters and leaves.

## Scripting

[Scripting](script/using.md)

- **Behaviors**: C++ classes on entities, with start, update, tick, collision and destroy hooks.
- **Fields** that are saved, shown in the Inspector and kept across a reload.
- **Hot reload** of your code - in the editor only.
- **Time control**: pause, step and time scale.
- **Events** between behaviors, and timers.

## UI

[UI](ui/using.md)

- **Canvases** that fit any window, with anchors, stacks, elements as large as their words or their children, clipping and scrolling.
- **Images, shapes and text**, in the engine's font or your own, sharp over a wide range of sizes - the letters of Europe's national Latin alphabets and of Vietnamese.
- **Buttons, sliders, toggles and choices**, with styles, and **key buttons** that rebind an action on the next press.
- **Settings screens with no code**: a control tied to one of the player's choices, such as the volumes, the mouse and its inverted look, the field of view, the quality and each graphics option under it, a window, fullscreen or borderless, vsync and the frame cap, or a choice of the game's own, such as its crosshair. A slider can show its value as a number in its unit.
- **Hints**: a line that says what the element under the pointer does, such as a settings row.
- **Tabs**: a row of buttons that each show their page and hide the others', such as a settings screen's.
- **Stats the player can show**: the frame rate and its 1% and 0.1% lows, the mean frame, the CPU's and the GPU's time, the latency from reading the input to showing its picture, and online the ping and the packet loss, in the order a game lists them. Each is the last whole second's, and the lows are the last 1000 frames'.
- **Menus that pause** the game, free the cursor and hide the HUD under them. A menu opened over another goes back to it, on a button or the menu's back key.
- **World to screen** and back, for names over heads.
- **Text fields** that the player types into, with a caret, and Enter heard by the game - one line, no selecting or pasting.
- **Splash and loading screen**, with the project's own logos. A level played alone begins as they lift, so its first second is seen and heard whole. The loading screen shows how far each step is, under the names of the game and the scene, or over the game's own picture for each scene.

## World and files

[ECS](ecs.md), [IO](io/using.md), [resources](resource/using.md)

- **Entities and components**: any struct that can be copied can be a component; entities have parents and children.
- **Hiding** an entity with everything below it, out of sight and hearing - it still collides and runs.
- **Equal steps** of the world at the project's tick rate, whatever the frame rate.
- **Scene files** in JSON, and **prefabs** that each instance can change and add to - no prefab in a prefab.
- **Assets named by their file**, prepared once for fast loading, and loaded again in the editor when the file changes.
- **Model import** from glTF, GLB, FBX and OBJ, with rigs and clips - one rig a file, no morph targets, no vertex colors.
- **Image import** from jpg, png, tga, bmp and hdr, compressed for the graphics card.
- **Coarser meshes** for the distance made from a mesh, and **lightmap coordinates** for the meshes that baked light falls on, made while you work.
- **Player files** for settings and saves, in a folder that can keep its name when the game gets a new one, and a save kept as a reflected struct, which a missing or damaged file reads as its defaults.

## The editor

[Editor](editor/using.md)

- **Scenes and projects**: new, open, save, recent projects, a start screen of examples.
- **The Inspector**, with a card for every component and behavior; edits of many entities at once; undo and redo.
- **The view**: a gizmo, snapping, orthographic views, a grid, any camera of the scene, and the game's screens, faint until you work on one.
- **Play in the editor**: play, pause, step, eject, and Stop restores the scene.
- **The Assets window**, with pictures, import, drag and drop, and a rename or move that every file follows.
- **Asset windows** for meshes, materials, textures and clips.
- **Prefabs**: save, apply to every instance, revert, unpack, rename, delete.
- **Terrain brushes**, an animation timeline, render and project settings.
- **Build and package** from the editor; new code loads when a build is done.
- **Crash recovery** of unsaved changes.
- **[AI agents](editor/agents.md)** of your own, in the AI Chat window or in your terminal, find, make and change what is in the open scene, build, play and look at the game, and read the assets, the log and the manual - off until you let them in, and one Undo takes back each change to the scene. The chat has the model, the effort and what is left of your limits beside your words, as far as the agent tells them.
- **A world that opens under the loading screen**, while the Hierarchy and the Assets window show gray plates that a soft light crosses.

## Tools and platforms

[Getting started](getting-started.md), [building](tools/building.md)

- **`vkm`**: one command from `new` to `package`.
- **Packaged games** on a shipping engine, with debug symbols kept beside them.
- **A bench**, `vkm bench`, that plays the packaged game from places you chose and fails when its frames take longer than you allowed.
- **Pinned toolchain**: the compiler, CMake and Ninja fetched on the first build.
- **Installers** for Linux and Windows, and an SDK archive.
- **Examples** to start a game from, each copied by `vkm new -t`: Light the Town, one player against the clock over two levels, with medals and a ghost of the best run, and Paintball, rounds for two to four players online, hosted from its menu, with a practice range alone.
- **Linux and Windows**, x86-64, GCC or Clang.
- **OpenGL 4.5** - the only backend.
- **A 60 Hz display** is the slowest that the engine is made for. Work that can wait takes a share of each refresh ([work ahead of need](core/work-ahead-of-need.md)).
- **8 GiB of memory** is the least that the editor is made for ([undo and redo](editor/worlds-and-undo.md#undo-and-redo)).
- **A server and a cook with no window**, a clean exit on a signal, and a crash report.
- **Tracy profiling**, sanitizer builds, and test suites that need no GPU.
