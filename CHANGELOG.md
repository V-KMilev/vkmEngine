# Changelog

Notable changes to vkmEngine, newest first. Each release is tagged `vX.Y.Z`.

## 2.0.0

The engine taken apart and put back simpler. Physics, audio, the network's transport, the platform and the test harness are libraries of their own beside vkmLog and vkmOpenGL. New are water from a pond to a spectral sea, baked shadows for fixed lights, sound the walls shape, debug drawing in the world, quality tiers a player keeps and a start that never shows black. A behavior is written one way, the editor works as other editors do, and every frame does less for the same picture. Games need porting: **Breaking**, at the end of this entry, says what each must change.

- **The libraries**: each is a repository of its own under `modules/`, with its own changelog for the detail, and each works without the engine.
  - **vkmLog 1.0.0** writes the log. Its headers are under `vkm_log/`, its levels are `Vkm::Log::Level`, and every `LOG_*` shows the compiler its format. The Console reads a line back as it was written (`Log::parseLine`).
  - **vkmPlatform 1.0.0** holds the window and its input, the thread pool, other programs, dynamic libraries and the user's folders, with GLFW inside it. No engine header names GLFW or the system, so a game cannot include them.
  - **vkmAudio 1.0.0** reads and mixes sounds and works out what walls and rooms do to them, with miniaudio inside it. How many sounds play at once is the project's `voiceLimit`.
  - **vkmNetwork 1.0.0** holds the socket and its address, the connection, reliable messages, the join token and the bit stream with its coders. The session, replication and prediction stay the engine's. A server asks the system for room for every seat's commands of the longest frame, so on Linux a server for many players needs `net.core.rmem_max` raised (`docs/net/using.md`).
  - **vkmPhysics 1.0.0** moves bodies, finds what touches and holds joints. It knows nothing of the ECS: `PhysicsSystem` hands it the scene's bodies and joints and writes back its answer. A `Joint`'s `holdHertz` says how fast its `holdTorque` brings the angle back.
  - **vkmOpenGL 2.0.0** is vkmGL renamed. Every OpenGL call goes through it, and a host checks its programs one at a time, so no frame waits on them all. vkmVulkan stands beside it and holds no code yet.
  - **vkmTest 1.0.0** runs the tests of the engine and of every library, each test in a process of its own.
- **The license** is the vkmEngine License 2.0. It covers the engine and every library, also a library used alone, and a packaged game carries each license in `licenses/`.
- **Water**: a `Water` on an entity with a `Mesh` makes it water - a lake, a river, a pool or the sea, each at its own level. It takes its share of the scene's waves and ripples, runs at its `flow` along the mesh's +U and reaches as deep as its `depth`. A behavior's `waterAt` answers which water a point is in and how its surface moves, and a `Buoyancy` body floats on whichever water it is in, carried by a river.
- **The sea's swell is spectral**: an FFT of the scene's `WaveShape` over up to three cascades, drawn on the GPU and answered by the same sum on the CPU, so a float rides the waves drawn. Crests sharpen and foam where the water squeezes, and the foam a crest left fades to lace.
- **Baked shadows**: a fixed light's shadows bake into lightmaps, from lightmap coordinates that the cook makes for fixed meshes of any size, beside your work, so no import waits for them. A mesh that only code makes fixed has none and is lit live. The bake runs a little each frame beside the game and redoes only what a fixed mesh, material or light changed. Lamps that never light the same place share a channel, so a level can hold any number. The scene sets the detail (`BakedLightSettings::detail`), and a small thing's shadow is as sharp in a wide level as in a small one. The lightmaps also hold how much of the sky each place sees past the fixed meshes.
- **The renderer**:
  - Color grading through a lookup table (`gradingLut`, `gradingStrength`): a strip graded beside a screenshot in any image editor, with as many squares as a texture holds. Render Settings starts one from the engine's neutral strip.
  - A lowered render scale is enlarged along edges and sharpened (Lottes), not stretched, and the UI stays sharp.
  - Two tone maps: ACES, the default, and Hable's filmic curve.
  - Levels of detail fade into each other rather than pop, and plants take their mesh's coarser levels with distance.
  - An `Outline` rims a mesh in one color, through walls if asked.
  - Screen-space reflections trace only near-mirror materials; a rougher one keeps its probe.
  - Every live shadow takes the same three-texel filter (Castano), so a light's size no longer softens its live shadows. A fixed light's baked shadow keeps its source's softness.
  - Moving bodies and rigs are drawn where they are at the moment of the frame, not where the last tick left them, so they move smoothly at any frame rate.
  - Gone, as no project used them: screen-space shadows, planar reflections, depth of field, area lights, particle ribbons and triggers, the anisotropic and height-mapped materials, and the Reinhard, neutral and AgX tone maps. What no project tuned - bloom, GTAO, the screen trace, the cull distances, a light's biases, texture filtering - is a constant.
- **Quality tiers a player keeps**: a game reads and changes the frame's settings through `graphics()`, and `setQuality` applies a tier: Performance, Low, Medium, High or Max. The runtime keeps a player's choices - what a tier sets, the occlusion cull, the window's mode, vertical sync and the frame cap - in `graphics.json` in their folder, and applies them over the project's at the next start. A packaged game opens fullscreen until its player picks a window.
- **Starting**: shaders compile on a thread of the driver's behind a live loading screen that names the step; the splash is an ident - a comet struck across the engine's mark, its heat glowing as a bloom - and the loading screen is water seen from above, a slow current the pointer stirs, its bar a wave. A world arriving is covered until its light is baked, and runs no tick until the meshes its colliders and water need have loaded, so nothing falls through a floor not yet there. The editor opens a project the same way.
- **A world is shown ready**: behind the splash and the loading screen the renderer draws every program its passes use in the current settings, from stand-ins of its own, then the arriving world's first draws. There too the world's objects go up and are placed in their lightmaps, and the cull makes room for it. The first frames of play pay none of this. The screen waits for what the world held as it came up, with its light baked from it once, and no longer: what a game adds or moves after that holds nothing up. The screen's frames are paced to one length, so it moves evenly. The log says each step of a world's arrival as it begins and ends, and while one waits the game and its window still answer: a quit, the close button, a scene asked for and a network session.
- **Sound follows the building**: the world's colliders shape what is heard. A sound behind a wall comes through quieter and muffled and opens up again through a doorway, and a hall rings where open ground stays dry, the reverb following the listener from room to room. On in every scene; the scene's Acoustics settings turn it off or scale the reverb, and a source or a one-shot request that must cut through can opt out.
- **Debug drawing**: `debugDraw()` draws lines and shapes into the world from a behavior, a system on any thread or the editor - lasting a frame, a tick or some seconds, depth-tested with dotted ghosts behind walls. The editor's world gizmos (colliders, lights' reach, probes, cameras, rigs, emitters, sound spheres, bounds) are drawn by it now, a game on the development engine turns any of them on with `setShown`, and a shipped game draws none.
  - View > Show > Acoustics draws the rays the ear casts: those into the room and off what they strike, and those to each sound, red where a wall stops one.
  - View > Show > Contacts draws where bodies touch: a dot at each contact and an arrow along its normal, longer the harder the solver pushed there.
- **Networking**: a server takes its players to the next scene; a joiner still loading is waited for, and a command made for the world before is not run in the next. A lag is made up for alike at every tick rate from 4 to 480, up to the round trip that the project names (`maxLag`, a second by default): a shot is judged where its shooter saw the target, a corrected player runs on, and no press is lost with a packet. `NET_PROTOCOL` is 17, so a 1.0.15 build cannot join a 2.0.0 one. Two builds that replicate different types, or a type with different fields, refuse each other; a type with a codec of its own is compared by its name alone.
- **Scripting**: one way to write a behavior. It derives from `Behavior<T>` and registers through its own `VKM_BEHAVIOR` block, and `VKM_GAME_MODULE()` writes a module's entries. `system/script/behavior_api.h` brings what gameplay reaches, and the module's build precompiles it. A behavior says the common things in one call: it reads input with `pressed`, `held`, `released` and `axis`, waits with `after` and `destroyAfter`, finds with `findNamed`, `findInScene` and `forEachBehavior`, casts with `cast` and `overlapSphere`, fades clips with `playAnimation`, hears a control with `onClick` and `onChange`, instantiates a `PrefabRef` here or everywhere, and asks `isAuthority()`, `worldTime()` and `worldPosition()`. A one-shot sound can vary its pitch by a `spread`. A field carries its range and tip on its `VKM_F`.
- **Input**: a project lists its actions in `project.json`'s `actions`, edited in Project Settings, and every host applies them before its world starts, so two ends that list the same actions play the same game. Keys and buttons bind by the engine's names ("Space", "Left Shift", "Left mouse"), the runtime keeps a player's rebindings in `bindings.json` in their folder, and every command carries the active camera's view.
- **UI**: `UI::button`, `slider`, `toggle` and `choice` build controls in a `Style`'s look, and `UI::column` and `UI::row` lay out their children (`ecs/ui_build.h`). A canvas that `pausesGame` stands the world still and frees the cursor while it shows, and its `toggleAction` opens and closes it.
- **The editor**:
  - Navigates, selects and drags as other editors do: orbit, pan and dolly, frame the selection, snap, Alt-drag a copy, range-select and reorder in the Hierarchy, copy, cut and paste entities between scenes, and keep unsaved changes through a crash, those from before Play with them.
  - Works at any size: what F frames, from a ring of centimeters to a landscape of kilometers, sets how far the wheel and a pan move you, where a new entity goes and what the camera sees.
  - A save does not write over a scene or a `project.json` that changed outside the editor before it has told you.
  - Assets open in windows of their own - a mesh, a texture, a material with its preview beside its values, a clip playing on its rig - and any panel floats out of the main window. The docked Material tab is gone.
  - One Console holds the whole log, the errors and the build, which **Stop** ends; toasts stack and lead to it, and the status bar points at what wants a look.
  - Assets come in from the library and the desktop, drop onto the Hierarchy and select their users; a prefab instance applies, reverts and unpacks from its card.
  - Create > Sea, Water and UI controls; an LOD's levels, the startup logos and fonts, and a previewed quality tier are edited in place.
  - The Inspector, Project Settings, Render Settings and the material editor draw a row for each reflected field, with the range and tip of its `VKM_F`; an override is marked on its own row.
  - Ctrl+G groups the selection under a new entity, and Create > Physics > Trigger makes a box that senses what enters it.
- **Faster**: draws batch by program rather than by material, and particles that cover much of the screen draw at half size; the shadows of what is fixed under the sun are kept, so a moving camera draws only the strip it uncovers, and one that comes, goes or moves only its own place, each drawn at the level of detail the layer's texels pick, whatever the camera picks; a shadow map drawn again tests only what moved, while nothing fixed has changed; an irradiance probe's face draws only what it sees; a world's first frame no longer allocates for each entity on the network session's behalf, which an offline game paid for too.
- **Background work fits the frame**: what the engine does before it is needed - sending assets to the GPU, a world's first draws, the light's bakes, a terrain's chunks and plants, building a scene under the loading screen - shares one small budget a frame in play, and most of each frame under the loading screen or the splash. What each kind costs is learned as it runs, on the player's machine, so on a slower machine the work takes mostly more frames rather than longer ones, and a faster one finishes sooner. A terrain's chunks and plants are made on worker threads, the chunk under a brush still in its frame. `vkm bench` reports the most each kind spent in a frame.
- **Fewer hitches as a world fills the GPU**: room for meshes, textures and objects is made before it runs out, and room for a frame in which every object moves is made behind the loading screen. What a layered material, a probe or an irradiance volume needs is made a piece at a time, in the frame's share for background work. So a frame rarely stops to make room on the GPU for what it draws.
- **Examples**: Light the Town, a game for one player, and Paintball, for two to four online, take the place of `the_lab`, `potion_runner`, `city_block` and `stress_arena`. `vkm new mygame -t paintball` starts a project from one, and its README walks through how it is made.
- **New projects and tools**: `vkm new` makes a project whose entry scene, `scenes/main.json`, holds a camera, a sun, a floor, a ball and a cube that spins, so what `vkm edit` opens is what `vkm run` plays. `vkm update` moves a project to this engine. `vkm bench` times a packaged game's views against the budgets its `bench.json` states, and fails a view over them. `vkm_runtime` takes `--windowed`, `--view` to show a debug view in place of the picture, and `--bench`; a screenshot named `.rgb` is the frame's bare rows.
- **Tests and the build**: each test is a ctest of its own, named for what it proves and labeled by its area, on a headless engine with a pinned clock. The end-to-end tests are a binary of their own, `vkm_e2e_tests`, each library's suite runs in the engine's ctest, and the suite runs on Windows as on Linux. Every target that GCC builds, a gameplay module too, vectorizes as at -O2, as its -O3 vectorizer compiles some code wrong. FreeType, ImGui's demo and all of basis_universal but its BC7 encoder leave the build.
- **The docs**: the manual is new. The engine is on one screen in `docs/README.md`, each part has a page named as its source folder with deep pages under it, each common task has a recipe, one page lists every feature, and `docs/getting-started.md` is a tutorial.
- **Fixed**:
  - A body whose colliders sit away from its entity's origin turns about its center of mass, not about the origin.
  - A fast body no longer passes through a thin floor or wall in one tick.
  - A character stays on the ground over a crest, and down a step no taller than its `stepHeight`.
  - A clip that moves a `Kinematic` body gives it its velocity, so a lift carries what stands on it and stops with the clip.
  - A crossfade back to a clip still fading out goes on from where that clip is, not from its start.
  - An active ragdoll's skin is drawn where its bodies are, not a tick behind them.
  - A ragdoll's bones weigh what those of a person do. By the size of their capsules alone a pelvis weighed far less than a thigh.
  - A body asleep wakes as the ground under it changes: a mesh or terrain collider given another mesh, scale or terrain, added or taken away. A static body moved by code, or a box or capsule changed, wakes nothing: call `Rigidbody::wake`.
  - The first bake of a world's probes and irradiance volume waits for its meshes and textures. It drew what had loaded by the first frame.
  - A reflection probe and an irradiance volume capture as far as a camera may draw.
  - Of more than 32 reflection probes the nearest are shown, and the log says that there are more. It took the first ones made, and said nothing.
  - A probe, a volume or a baked light that was moved is captured again a second after it rests, at every frame rate.
  - A frame with more lights than it can hold keeps the ones nearest the eye, where it kept the first ones made.
  - Every light of the frame that reaches a place lights it. Past 64 over one place the rest went dark there, cut along squares of the screen.
  - A body farther than 512 meters from the world's origin replicates where it is, as far as the physics lets a body go, and as fast.
  - A client's own character is not corrected on a connection that loses nothing: both ends run a stick's push and a view as the packet rounds them.
  - `vkm run --players` starts the players once the server is ready, however long it takes to start. It gave the server one second.
  - A terrain's layer grows as many plants as its density asks, up to a budget all terrains share. A square grew at most a fixed few.
  - A second click in the frame of the first is a click.
  - A hierarchy is as deep as memory allows: a chain of entities, a UI nested in itself and a mesh far below its rig are walked, never recursed into. A chain deeper than 32 entities was cut short, with a warning.
  - A wide character finds ledges, ceilings and steps as a narrow one does: its probes are narrower than its capsule by how deep a body rests, not by a twentieth or a tenth of its radius. A curb exactly as tall as `stepHeight` is climbed.
  - A climb up a step takes `stepClimbTime`, a new field, for the whole `stepHeight`, and ends at the first tick that brings the character no higher, as under a ceiling. It hung on for three times its length.
  - The vertical part of a character's `moveInput` changes nothing: on a slope it made the character faster or slower.
  - `Random::range` and `Rng::nextInt` over all of `int`, or more than half of it, draw from the whole range. Over all of it they always gave the least value.
  - A plant has as many parts as it is given. It had at most eight.
  - A ray through the screen, as the editor picks with and `pointerRay()` gives, passes through what is under the cursor however far the camera is from the world's origin. With the camera 10 km out, it missed a point 900 m away by more than a meter.
  - A rig of more than 1024 bones imports.
  - A model file with a part that does not cook is cooked once for it, and not again at each load that asks for that part.
  - A marker moved in a clip's settings cooks no mesh of its file again.
  - A dropped model is placed only in the scene it was dropped in, and not into a running game. It went into whatever was open when its import ended.
  - A cook waits for its files however long one takes. It gave up once none was done for 30 seconds.
  - The installer unpacks beside the engine, so a temporary folder on another drive does not matter. An engine already there goes only once the new one is in its place.
  - Bloom glows alike at any exposure. Where a bright scene took the exposure down, it faded from four stops below and was gone by six, and a light's halo grew narrower as the exposure fell.
  - Bloom spreads over the same share of the screen at any resolution. At 2160 lines it reached half as far as at 1080.
  - A layered material's arrays keep the size of its largest map. A map larger than 2048 texels was read coarser, without a word.
  - A second install while one runs is refused, and leaves the first and the engine as they were. It deleted the first one's download. A download the installer cannot finish is not tried again: run the line again.
  - A forged Hello, or a forged Challenge or Refuse, could turn a joining client away. The server says nothing until a Hello echoes its token, a client draws its first token, and a Challenge echoes it, so no forger can answer for the server.
  - Two processes that cook one project at once, such as the editor and `vkm cook`, keep each other's work: a save of the cooked table merges under `cooked/table.lock`.
  - A shipped game logs no FPS line, which blocked the frame while the disk flushed.
  - A terrain's layers follow the texture anisotropy setting, their normal and data maps up to 4x. They kept 8x.
  - A particle's box point drew its axes in the compiler's order, so a GCC build and a Clang build made other particles from one seed.
  - Characters stepped in the order that adding and removing them left, so two alike worlds drifted apart. They step by slot.
  - A scene opened without its module loads the assets that only its unregistered behaviors name. A save without the module dropped them.
  - A material whose texture was missing lost that map at its next save. The name is kept, and the miss is an error.
  - An `overrides`, `components`, `environment` or `physics` that was no object loaded as nothing, and the next save wrote defaults over it. The load is refused, naming where. A fog set to scatter wholly forward drew a fault; it draws clamped.
  - `project.json` and the editor's settings warned of a wrong field without naming the file. The world's fingerprint, which a client compares with the server's, covers the prefabs a scene instances.
  - A reference to an entity inside a prefab instance - a Joint tied to a body in it - was lost on every load, Stop and a script reload included. A scene keeps where each instance's entities stood (`"slots"`), and the loader builds its instances before it reads a component. An instance whose prefab will not open keeps its entities, empty, in their slots, so a save while the file is away loses no reference into it.
  - Stop puts every entity back under the id it had at Play, so an undo kept over Stop names what it named.
  - Stop puts each terrain back as it was at Play. It read the terrain's file again, and kept what play dug when that file would not read.
  - A scene whose asset name is no string, whose ragdoll's bones are no list of objects, or whose animation track or keys are of the wrong shape loaded them as empty with no word. It fails the load, naming the entity and the component, as any field of the wrong type does.
  - On Windows with long paths on, a game in a folder past 260 characters lost its own folder and looked for its shaders elsewhere. The folder is read at any length.
  - A sky's HDR image was decoded in the frame that named it. It decodes on a worker, and the sky keeps the light it had until the image lands.
  - A glTF whose skin gives fewer inverse binds than it names joints read past its data. It is refused, naming the file, as is an image a model carries past 2 GB.
  - A hand-edited import setting of the wrong type stopped `vkm_cook` and `vkm package` with a JSON error naming no file. It is reported, naming its `.import` file, and read as its default.
  - A level of detail made in the editor and the one a cook on a clean clone makes were other bytes under one key. A level is decimated from one order of its base.
  - A collider made in play from a mesh still loading took part only once the mesh landed, so a body could fall through it. The ticks wait for that mesh, so the collider takes part from the next tick.
  - A flat-stored `.hdr` 8 or more texels wide decoded its first row alone, as GCC 15.2 compiled the decoder wrong.
  - Roboto Medium, the font a `UIText` draws in, was v2.001 of 2014. It is v2.137.
- **Breaking**: what to change in a project made for 1.0.15. A scene, a material or a prefab of one entity that still holds a gone field loads. The log names the field once, the next save leaves it out, and what took its place starts at its default. So port a file before you save it, and read the Console as each scene opens.
  - **To begin**: `vkm update`, or **Update and Open** in the editor, moves the project to this engine, as does setting `"engineVersion": "2.0.0"` in `project.json`. Then build it, as a host refuses a module built for another version. CMake 3.28 or newer is needed. An engine checkout runs `git submodule update --init --recursive`: vkmGL, GLFW, miniaudio, FreeType and basis_universal leave `modules/`, and the engine's own libraries come in.
  - **Prefabs**: a prefab with children, as 1.0.15 saved it, is refused, and its instances stand empty in their scenes. Make it again and save it over the old file. Or edit the file: add 1 to each entry's `parent` and set its `version` to 4. A prefab is saved as version 6 and a scene as version 5, which 1.0.15 cannot open.
  - **The project**: `project.json` keeps only what the project changed, and its `description` is gone.
  - **Assets**:
    - A project's `library/` folder and a scene's `assets` list are gone. An asset is named by its file under `assets/`. What a model, an image or a sound was named by stays its name.
    - A material no model brings is a `.material` file. Each recipe in `library/materials/` holds one as its `source`: save that object as a `.material` under `assets/`, and pick it where the old name stood.
    - What an import sets differently is in an `.import` file beside the art.
    - The generated cubes, spheres and materials are gone, and so is every name that is no file's. Pick a mesh from a file in their place.
    - `project.json` lists a font by its file alone, where an entry had a `name` and a `file`.
    - A sound loops whole: a wav's own loop point is not read, and `loopStart` is gone.
  - **Water**: the `Ocean` component and a material's `waves` are gone. A `Water` on a mesh's entity makes it water, and the waves are the scene's, in `Environment::waves`. Create > Sea makes the sea, or give the sea's mesh a `Water` with `waves` 1, `ripples` 1 and `depth` 0, its `foam` the `Ocean`'s `foam`. The wind, the fetch and the rest of the old `Ocean` that shaped its waves go into `waves.shape`, its `calmRadius` and `stillRadius` beside it, and `calmCenter` is the `Ocean` entity's X and Z. Its `waterlineFoam` is the `Water`'s `waterline`. Its `waveCount`, `shortestRipple`, `foamColor` and `detailScale` have no place now.
  - **Components gone**: `PlanarReflector`, so a flat mirror reflects what is on screen and its probes; `ParticleTrigger`, so a particle no longer sets off another emitter.
  - **`Light`**: `castShadows` is `shadows`, which is `None`, `Live` or `Baked`. `enabled` is gone: hide the light (`Hidden`). The `Rect` and `Disk` types are gone with `areaWidth`, `areaHeight`, `areaRadius` and `twoSided`; such a light loads as a directional one, so make it a point or a spot with a `sourceRadius`. `shadowBias` and `shadowNormalBias` are the engine's own now.
  - **Showing and hiding**: `Mesh::visible`, `Decal::enabled`, `UIElement::visible` and `UICanvas::visible` are gone. `Hidden` on an entity hides it and all under it, and `setHidden` adds or removes it. What an old field hid shows until it is hidden again.
  - **UI**: `UIButton::eventId` is gone: a behavior hears a button by its entity. `UICanvas::scaleMode` is gone: a `referenceHeight` of 0 draws a canvas at its own size. A `UIChoice` stops at its last option, where it went round to the first.
  - **Effects**: a `ParticleEmitter`'s rate by the way it travels is spelled `ratePerMeter`. Rename the key in each scene and prefab before you open it. The `Ribbon` way to draw particles is gone, and such an emitter loads drawing `Billboard`s; `Trail` draws a strip behind each particle.
  - **Level of detail**: `LODLevel::maxDistance` is `fromDistance`. The entity's `Mesh` is the nearest level, and each `LODLevel` says how far off it begins.
  - **Physics**: `PhysicsSettings::solverIterations` is gone: `subSteps` sets how finely each step is solved. A `Ragdoll` holds its `root` and `bones`, and its `boneLayer` is gone: build it again. Contacts play out a little differently, so try again what you tuned by hand, and a replay or a recorded hash from 1.0.15 does not hold. A box's half size and a capsule's radius are at least 1 cm, where they were 1 mm, and the physics' world reaches 1 km from the origin along each axis (`Physics::MIN_SIZE`, `Physics::MAX_EXTENT`).
  - **Camera**: the depth of field is gone, with `focusDistance`, `dofAmount` and `dofMaxBlur`.
  - **Environment**: gone are the sky's `rayleigh`, `mieG` and `aerialPerspective`, the night's `moonTilt`, `moonAngularRadius`, `starIntensity` and `starDensity`, and the fog's `resolutionX`, `resolutionY` and `resolutionZ`.
  - **Probes**: `ReflectionProbe::intensity` is gone, its `resolution` is the project's `probeResolution`, and the `bakeVersion` of a reflection probe and an irradiance volume is gone.
  - **Materials**: `anisotropy`, `anisotropyDirection`, `heightScale` and the height map (`heightTexture`) are gone.
  - **The project's `render` settings**: gone are `probes`, `screenShadows`, `gtaoRadius`, `gtaoIntensity`, `gtaoPower`, `ssrMaxRoughness`, `ssrMaxDistance`, `bloomStrength`, `bloomThreshold`, `bloomKnee`, `bloomRadius`, `adaptBrighter`, `adaptDarker`, `cullMaxDistance`, `cullMinPixels` and `textureFiltering`. The tone maps are `"ACES (filmic)"` and `"Hable (filmic)"`: a project that names `"Reinhard"`, `"Khronos PBR Neutral"` or `"AgX"` draws with ACES. The quality tiers are `Performance`, `Low`, `Medium`, `High` and `Max`; `Ultra` is gone. `Performance` is new and the first, so a tier your game saved as a number reads as the one below it.
  - **Headers**: the engine's headers moved, by subject. Include `system/script/behavior_api.h` alone, which brings what gameplay commonly reaches.
    - `logger.h` is `vkm_log/logger.h` and `l_assert.h` is `vkm_log/assert.h`. A module's build names its log category, `"GAME"`: take out a file's own `#define VKM_LOG_CATEGORY`. `LogLevel::FATAL` and its siblings are `Vkm::Log::Level::Fatal` and so on. The macros left are `LOG_DEBUG`, `LOG_INFO`, `LOG_WARNING`, `LOG_ERROR` and `LOG_FATAL`, and the `_C` forms of Info, Warning and Error; `LOG`, `LOG_TRACE`, `LOG_VERBOSE` and the other `_C` forms are gone. A `LOG_*` call shows the compiler its format, so one whose arguments do not fit warns.
    - `core/reflect.h` is `base/reflect/reflect.h`. What was in `core/math/` and `core/event/` is in `base/math/` and `base/event/`, but `core/math/bounds.h` is split into `base/math/aabb.h` and `base/math/ray.h`, and `core/event/bus.h` is gone. `core/fnv1a.h`, `core/utf8.h` and `debug/profiler.h` are in `base/`.
    - What was in `ecs/component/core/` is in `ecs/component/scene/`, but `net_local.h` is in `ecs/component/net/`, with `net_spawn.h` from `ecs/component/prefab/`. Lights, probes and volumes are in `ecs/component/light/`, decals and particles in `ecs/component/effect/`, `ecs/component/render/terrain.h` is in `ecs/component/landscape/`, and `ecs/environment.h` and `ecs/physics_settings.h` are in `ecs/settings/`; `missing_assets.h` is gone.
    - `io/project.h` is `io/project/project.h`, and `io/reflect_json.h` and `io/json_file.h` are in `io/json/`.
    - Of the others, `debug/engine_error_log.h` is in `debug/error/`, `platform/input/input_map.h` is `core/input_map.h` and the rest of `platform/input/` is in `input/`, `system/ui/`'s events, screen view and draw data are in `core/frame/`, `net/prediction/` is `net/latency/`, `net/wire/bit_stream.h` is in `vkm_network/`, `system/render/render_settings.h` is in `io/project/`, `system/physics/query/query.h` is `system/physics/query.h`, `script_component.h` is in `ecs/component/script/`, `system/script/reflected_behavior.h` is `system/script/behavior.h`, and `module_entry.h` is in `system/script/module/`.
    - A game includes no GLFW header: `glfw_include.h` is gone, as is `platform/input/input_handle.h`. `core/engine_config.h` is gone, and its limits sit beside their subjects: `Config::MAX_LIGHTS` in `system/render/render_limits.h`, the tick rate's in `io/project/tick_rate.h`, and `Config::MAX_PLAYERS_PER_GAME` and `Config::clampSeats` in `io/project/project.h`. The light grid's size, the shadow casters' counts and the cascades are the OpenGL backend's own, which a game does not read.
  - **A game's module**: `VKM_GAME_MODULE()` writes the entries every module has, where `vkmModuleEngineVersion` and `vkmRegisterBehaviors` were written by hand and `registerBehaviors` was called. `vkmSetupNetwork` takes a `GamePlayers&` where it took the `NetSession&`: it holds the session's `onSpawn` and `spawn`, and nothing else. `vkmBuildScene` is gone: the world a game starts in is its `entryScene`, so save that world as a scene, or let a behavior in an empty one build it in `onStart`. The runtime and the server refuse a project that names no `entryScene`, and the editor's Save As makes the scene it saves the entry scene when there is none.
  - **Behaviors**: a behavior derives from `Behavior<T>`, which was `ReflectedBehavior<T>`; the class under it is `BehaviorBase`.
    - Its block opens with `VKM_BEHAVIOR(...)` in place of `VKM_REFLECT_BEGIN(...)`, which also registers it, and a `Behavior<T>` without one does not compile. Include its header in one of the module's `.cpp` files, or it is not registered. Any other reflected struct keeps `VKM_REFLECT_BEGIN`.
    - A field that names an asset is an `AssetRef` that holds the asset's handle: pass it where a handle is asked, where you called `resources().find(ref)` or read its `name`. One that names a prefab is a `PrefabRef`.
    - A behavior has new calls of its own, such as `pressed`, `held`, `axis`, `cast`, `after`, `camera` and `isAuthority`. Inside a behavior each hides a free function of that name, such as your own `isAuthority(role)`, and a field of yours of that name hides the call. The template's field `axis` is `spinAxis` for that reason.
    - In `onUpdate` a moving body's `Transform` is where the frame draws it, a little past its last tick, and a position set there is kept as a teleport. Steer a body in `onFixedUpdate`.
  - **A behavior's calls**:
    - `render()` and `projectRender()` are `graphics()`, with `settings()`, `set()` and `project()`. `withPreset` is `graphics().setQuality(tier)`, and the runtime keeps the player's choice. The window's mode, its vertical sync and the frame cap are set there too, and the cursor's mode through `input()`. `window()` only reads.
    - `ocean()` and `findOcean` are `waterAt(point)`, and an `OceanSample` is a `WaterSample`.
    - `findEntityWithBehavior` and the free `findBehavior` are gone: ask a behavior's own `findBehavior<T>(entity)`, `findInScene<T>()` or `forEachBehavior<T>(...)`. `findActiveCamera(scene())` is `camera()`.
    - `spawn` takes a name, and then a parent. `Prefab::instantiate` and `net().spawn` are `instantiate` and `instantiateShared`, which take a `PrefabRef`.
    - `subscribe<Event>(...)` is `subscribe(...)`: the event is the one the function takes. `UIClickEvent` and `UIValueEvent` name the control by its `entity`; `onClick(button, ...)` and `onChange(control, ...)` hear one.
    - `raycast` and `spherecast` return the hit, or nothing, where they filled one in.
    - The clock's calls lost their `get`: `getDeltaTime()` is `deltaTime()`, and so on.
    - `input()`, `clock()` and `net()` return small handles, `GameInput`, `GameClock` and `GameNet`. A function of yours that took an `InputMap&`, a `Clock&` or a `NetSession&` from a behavior takes one of those. `input().actions()` is gone: a controls screen lists `project().actions`.
    - `ProjectPaths` is `Roots`, in `io/project/roots.h`, and a behavior's `playerFile(name)` names a file in the player's folder.
    - `AnimationSystem::applyAnimation(a, t)` is `poseAt(a, a.time, t)`, and `Math::rayThroughNdc` takes the inverse view and the inverse projection, where it took their product.
    - `ReflectJson::fromJson(json, value)` takes the file it read, for its warnings: `fromJson(json, value, path.string())`. `graphics().set()` asserts on a value the renderer does not take (`RenderSettings::revertUnrenderable` says which), and keeps what it drew with where asserts are off.
  - **Input**: the actions are listed in `project.json`'s `actions`, where `InputMap::define` was called, or in Project Settings: `"Jump": ["Space"]`, `"Move/Right": ["D", {"bind": "A", "scale": -1}]`. An action no one listed is never pressed. `pressed("Jump")` and its siblings read the tick's command in `onFixedUpdate` and the frame elsewhere. The engine sets each command's view from the active camera, so `setView` is gone. The runtime keeps a player's bindings, so `saveBindings` and `loadBindings` are gone. A key is a `Platform::Key`, where it was a GLFW number, and `InputBinding::key` and `InputBinding::mouse` make a binding, where `InputSource` was named.
  - **Animation**: an `Animation`'s tracks are `position`, `rotation` and `scale`, where they were `positionTrack`, `rotationTrack` and `scaleTrack`. A track's `setEasing(...)` is its field `easing`, and `getValue` is `valueAt`. `crossFadeTo` takes `AnimationEnd::Loop` or `AnimationEnd::Hold` in place of whether to loop.
  - **Math**: `Easing`, `easingFunction` and `damp` are in `Math`, as `Math::Easing`, `Math::easingFunction` and `Math::damp` (`base/math/damp.h`). `Math::WORLD_AXIS_X` is `Math::WORLD_RIGHT`, `Math::WORLD_AXIS_Y` is `Math::WORLD_UP`, and `Math::WORLD_AXIS_Z` is `-Math::WORLD_FORWARD`.
  - **Assets in code**:
    - `loadCookedMesh`, `loadCookedTexture` and their siblings are `loadAsset<MeshAsset>(name, resources())`, in `io/asset/asset_loader.h`. `AssetLibrary` is `AssetFolder::project()`, in `io/asset/asset_folder.h`.
    - `generateCube`, `generateSphere`, `generateCylinder`, `generateDefaultMaterial` and the other generators are gone: load a mesh from a file, or fill a `MeshAsset` by hand. Its `boundsMin` and `boundsMax` are its `bounds`, which `computeAndSetBounds()` sets.
    - A texture says its pixels by `TextureInternalFormat` alone: `TexturePixelFormat` and `TexturePixelType` are gone.
    - An `AudioClipAsset` is made by `Audio::Clip::make`, and `ClipSamples` is gone. `sampleRate` and `channels` are calls.
    - A `SkeletonAsset`'s `bindPose` holds a `BonePose` a bone, where it held a `Transform`.
  - **A networked game**:
    - `NetSchema::get().replicate<T>(name)` is `NetSchema::replicate<T>()`. The type needs a reflect block, and then needs no `netEncode` and `netDecode` of its own. `netKeep` is `netCopyExact`.
    - A codec takes a `Network::BitWriter&` and a `Network::BitReader&` (`vkm_network/bit_stream.h`), whose calls are `writeU32`, `readU32` and so on, where they were `u32`, `u8` and `bits`. `Quantize::toSigned` and `Quantize::fromSigned` are in `Network` (`vkm_network/quantize.h`).
    - `net().replaying()` is `isReplaying()`, `net().worldTime(clock())` is `worldTime()`, and `NetSession::Rewind(...)` is `net().rewind(scene(), shooter)`. `host` and `connect` take no tick rate, and `ending()` says why a session ended, where `lastError()` did.
  - **Types that moved to a library**: `RigidbodyMotion` is `Physics::Motion`, `JointType` is `Physics::JointType`, `AudioRolloff` is `Audio::Rolloff`, `NetAddress` is `Network::Address` and `WindowMode` is `Platform::WindowMode`. They are in `Vkm`, not `Vkm::Engine`. `Rigidbody::supported` is gone: its `supportBody` is the body it stands on, or none. vkmGL is vkmOpenGL.
  - **Tools**: `vkm build` lost `--compiler`, `--generator` and what followed `--`, and `vkm package` lost `--out` and `--name`. In the editor the Material tab is gone: a material opens in a window of its own. The first cook bakes every asset again, and a package holds `licenses/` where it held `LICENSE-vkmEngine.txt`.
  - **CMake**: the SDK no longer exports `vkmEngine::vkm_warnings`, so a game's `CMakeLists.txt` that links it drops it. `vkm_add_gameplay_module` adds the precompiled header, the log category and GCC's -O2 vectorizing itself.
  - **On the player's machine**: a packaged game opens in fullscreen until its player picks a window, while `vkm run` and the bench stay windowed. The editor's own preferences start afresh.

## 1.0.15

Terrain: ground sculpted, painted and planted in the editor, and the lab rebuilt on it.

- **Terrain**: a heightmap asset kept in a `.terrain` file, drawn by a `Terrain` component in chunks at four levels of detail, painted with up to four materials, and grown with plants from painted density - the same plants on every load and every end of a networked game. A `Terrain` collider part walks on it as drawn. `TerrainBrush` makes the editor's edits from gameplay too: a crater, a dug trench. A terrain regrids to a new resolution keeping its shape, paint and plants.
- **Layered materials**: a material can blend up to four materials by a weight map, each at its own tiling.
- **The Terrain window** (Window > Terrain, Ctrl+5; Create > Terrain opens it): tools to raise, lower, smooth, flatten, paint and grow, the brush and its profile, the layers and plants as tiles, and the grid's size and resolution. `[` and `]` size the brush and Esc puts it down; each stroke is one undo step, and Stop puts back whatever a play session dug. Key bindings print as their keys (`[`, `Esc`).
- **`Behavior::restartScene()`** starts the scene being played over: the file `loadScene` last loaded, else the entry scene, or under the editor the scene as Play found it.
- **Networking**: a component the server takes away goes from every client, and a joiner keeps the exact pose of what the server never moved rather than its quantized copy. `NET_PROTOCOL_VERSION` is 12, so a 1.0.14 build cannot join a 1.0.15 one.
- **`the_lab`** replaces `physics_lab`: a world at the head of a cove on one terrain - the obstacle course, a plaza round a campfire, a material gallery, a demolition range on the beach, a pier and a ship - every part of it an engine feature at work.
- **Fixed**:
  - A client whose first frame runs long - a bake, a load - no longer gives up on the server before it has said Hello; one frame adds at most a quarter second of silence.
  - No editor key acts while a gizmo drag or a brush stroke is held, so undo, save and Play never land on half a gesture.

## 1.0.14

Effects: particles rebuilt around what effects are made of, drawn as cards, ribbons, trails, lit smoke and heat haze; mirrors and still water reflect the scene; and the engine ships an effects pack.

- **Particles**: emission shapes, per-particle ranges, curves and gradients over a life, drag and swirl, a rate per meter traveled, collision with bounce and life lost, and `ParticleTrigger` sub-emitters on birth, death and strike. Flipbooks fade frame into frame and take a normal map, so smoke is lit by its own folds; an emitter can light what is round it. A scene saved with the old start and end fields is refused; re-save it.
- **Drawn as strips**: a ribbon through an emitter's particles or a trail behind each, additive, alpha or as heat haze. Alpha particles are lit by their cluster's lights through their shadows.
- **Planar reflections**: a `PlanarReflector` draws the scene mirrored in its plane, glass and particles included, for mirrors and still water; the screen trace covers the rest.
- **Materials** repeat and slide (`uvScale`, `uvOffset`, read from a glTF's `KHR_texture_transform`) and can be box-mapped, a map read off the object's own box so a stretched cube keeps its texture square.
- **A light flickers as a fire does** (`Light::flicker`), without rebaking the probes.
- **Create > Effect** copies an explosion, a campfire, a torch or a plume of smoke from the engine's `content/effects` into the project and places it. The emitter card edits curves, gradients and ranges.
- **`QueryParts`** gathers a filter's parts once and answers many rays as `raycast` does. `SkeletonAsset::indexOfUnqualified` finds a bone with or without its rig's namespace. `RenderSettings::SHADOW_RESOLUTIONS` names the shadow atlas sizes.
- **Faster**: a probe refreshes only for the lights that reach it, and rests between refreshes; a mirror draws only the screen it covers and a capture only what each face holds; a scene's materials upload with it rather than when first seen.
- **Fixed**:
  - A material a behavior names keeps its textures, and a library material its maps.
  - A reflection hit counts the depth span of its texel, so glossy floors show no dashes.
  - Screen shadows reach a contact's length, not a run of pixels.
  - A traced reflection stands for a clear coat's reflection too.
  - A particle whose sprite is still loading is not drawn as the checker.
  - The draw distance is measured to a box's nearest point.
  - A glTF requiring `KHR_texture_transform` imports.

## 1.0.13

The engine designed for itself: every second way to say one thing removed, and its users ported. Saved files and code written against a removed shape need porting; nothing reads the old one.

- **The guides say it once**: nothing stays because a game, an example or an old file uses it, and a change carries its users with it (`docs/guides/implementation.md`, section 7).
- **Removed**, each for the one way that stays:
  - `RenderBackend`'s default answers; every backend states its own.
  - `vkm help` (`-h` stays), `--host`, `SOURCES` in `vkm_add_gameplay_module` and the toolchain-check switch: a mismatched compiler is always an error.
  - `addBinding` and `clearBindings`: `rebind` writes a player's bindings.
  - `registerBehavior<T>()`: `registerBehaviors<A, B, C>()` registers.
  - `instanceRoot`, `dockNextBeside`, `screenshots()` and the "Untitled" project name: a project is named by `project.json`, else its folder.
  - `kind` on a material recipe, `applyInline`, the cooked asset's spare source keys and stand-in maps on the default material.
  - Two-resolution spheres (`generateSphere(resolution)`), a plane's height (its second extent is its depth), nullable slot lookups and `parallelFor`'s index-free callable.
- **Formats that changed**: render enums in `project.json` and the editor's settings by name, a ragdoll bone's `bodyFromBone`, an embedded image's `#Color`/`#Data`/`#Normal` suffix, and a prefab entry's required uid. An older file is refused or re-saved, not read.
- **Fixed**:
  - A deleted subtree put back re-points every entity field, a slider's knob included.
  - An override never holds an entity field of any component.
  - A light with no reach casts no shadow.
  - A query ignoring an entity skips its ragdoll's bones.
  - A client forgets the track of an entity the server lost.
  - A name inside a list survives an unresolved load.
  - A damaged cooked texture's enum bytes are refused, not read as RGBA.
  - An unknown or mistyped texture wrap, filter or decimate ratio is reported, not thrown.

## 1.0.12

A settings row and voice priorities.

- **`UIChoice`**, a setting's "< High >" row: two buttons step an index through its options, wrapping, a `UIValueEvent` carries the index, and the option is written into a `UIText`. The look stays the project's.
- **Voice priorities at the cap.** At `MAX_ACTIVE_VOICES` a new sound takes the place of a voice it outranks - one of lower priority, or of its own and quieter as heard - so music set above the rest is never cut. `AudioSource` and `PlaySoundEvent` carry the priority; a scene saved without it reads its sources at 0.

## 1.0.11

Auto-exposure, as an option.

- **Auto-exposure**, off by default: the scene's HDR color is counted into a histogram on the GPU and read back without the frame waiting, and the exposure moves toward the lit middle of the frame. `RenderSettings::exposure` adds on top. A `project.json` without the new keys reads with it off.
- **Declined, with their reasons in `engine.md`:** LTC area-light specular, and a nearest-depth shortcut for the soft shadow's blocker search.

## 1.0.10

The shaders and the manual, each said once.

- **One copy of each shader helper**: area lights, the frame across a direction, the atmosphere, the near-plane ray, f0 and the B-spline combine are shared, and the forward shader's main reads as named steps.
- **The capture's sun map is a class of its own**, `GLCaptureShadow`.
- **The manual says what a thing is, how to use it and what it promises.** Measurements, hardware, history and restated headers are out, and every page was read against the code; `engine.md`'s settled decisions say what would reopen each.

## 1.0.9

Frame time, and quality tiers built over a project's settings.

- **Quality tiers.** A render scale (the scene at fewer pixels under a sharp UI) and a switch for soft shadows step Medium and Low down. A tier is built over the project's own settings (`projectRender()`), so picking High after Low keeps none of Low's offs. A settings screen can offer the monitor's modes.
- **Faster frames**, the same picture:
  - `parallelFor` splits its range eight chunks a thread, so no thread waits on one the OS held back.
  - High traces reflections at half resolution, gathered back by the hits on each pixel's own surface.
  - A point in a soft shadow's umbra skips the filter.
  - A mesh whose `movable` is off is worked out once; shadow tiles sign their fixed casters at once, so a still view redraws no shadow.
  - A material using none of the optional features draws with a plain forward program.
  - Asset sync and the shadow prepare look a handle up once a run.
- **The occlusion cull reads the CPU cull's world boxes**, so posed characters and water are culled too.
- A `project.json` or scene saved without the new keys reads them at their defaults.

## 1.0.8

OpenGL 4.5, and an engine that names no graphics API.

- **The engine names no graphics API.** The window takes a `WindowSurface` from the host, which the OpenGL backend implements, and the editor draws through `EditorRenderHooks`; `vkm_core` links no GL.
- **Reversed 32-bit float depth.** Clip z runs 0 to w, and the eye's depth is reversed into a float buffer, so two walls a centimeter apart a kilometer away no longer fight.
- **Direct state access, and per-frame data through a ring.** The backend edits GL objects by name, and draw lists, matrices, palettes and particles stream through one persistently mapped, fenced ring.
- **OpenGL 4.5 is the floor**, and the engine pins vkmGL 1.0.0.

## 1.0.7

The OpenGL renderer taken as far as it goes without a temporal filter.

- **Screen-space shadows.** The key light's contacts the cascades are too coarse for - a foot on the floor, a pebble, a crease - found in the depth buffer by Graham Aldridge's method (SIGGRAPH 2023), with no noise and no history, so a still frame shades the same every time. `screenShadows` turns it off and the Screen Shadows view shows it. Its shader keeps its source's Apache-2.0 notice.
- **Smoke takes the light.** An alpha-blended particle's color is an albedo, lit at its center by every light through its shadow and by the environment, so smoke in shade is dark and smoke over a fire glows; an additive particle still gives off its color. Re-check the color of an alpha emitter authored to glow.
- **Decals are lit as the surface under them**: by every light through its shadow and by the reflection probes, where they took the sun and the sky alone.
- **Sheen and anisotropy follow their glTF extensions.** A sheen dims the layer under it by what it reflects and catches the sky's light as well as the lamps'; brushed metal reflects the sky stretched along its brushing, and the import keeps the brushing's rotation.
- **The irradiance volume follows its lights and its sky.** The bake keeps what each probe sees as surfaces, and a moved sun, a lamp switched on or a new sky lights them again, a gather a frame. Light bounces six times, not three. A grid holds at most `IrradianceVolume::MAX_PROBES` probes; a larger one is scaled down, and the Inspector says so.
- **Reflection probes follow their light too**, captured again a step a frame into a spare layer and swapped in whole, so no frame shows half a probe.
- **GPU occlusion culling, as an option.** `occlusionCulling` (the Culling card, or a project's `render` block) skips the vertex work of what other geometry hides. It pays where much of the scene is hidden, so it is off by default: `examples/city_block`, 63,000 meshes walked at street level, is the scene it is for.
- **Fixed:** GTAO darkened an open wall beside the lens, where a slice ran the wrong way.
- **Removed:** `dilateProbeGrid`, the CPU repair of a probe grid. The bake repairs refused probes on the GPU; `probeFillWeights` gives the blend.

## 1.0.6

Fixes and frame time, before the renderer's new features in 1.0.7.

- **Steadier frames on SMT CPUs.** The thread pool sizes itself by physical cores, not hardware threads, so the main thread is stalled less often waking workers: a game at Ultra keeps 1% lows of 88-96 fps where it had 80-85, and 0.1% lows of 77-84 where it had 44-69.
- **A first launch compiles the engine's largest shader once, not twice**: the forward pass and the probe captures share it, about 6 s off a cold start.
- **GTAO no longer darkens open walls toward the frame's edges**, which it did to 92% at the edges of a 70 degree view, and reaches as far with the camera rolled as level.
- **Orthographic views** keep their ambient occlusion, depth of field and screen-space reflections near the camera, where they read 50 m of the scene as a held weapon's.
- **A reflection probe being dragged bakes once it settles**, not on every frame it moves.
- **Measured and left out:** cone specular occlusion from GTAO's bent normal, and visibility-bitmask GTAO, each looked worse than what it would replace; why is in the settled decisions (`docs/guides/engine.md`).

## 1.0.5

What a port of another engine's game ran into first.

- **A first-person view.** A mesh says who draws it (`Mesh::seenBy`): a body the player's own camera does not see but that still casts its shadow and shows in reflections (`AllButEye`), arms only that camera sees (`EyeOnly`), and a weapon on the viewmodel layer (`Viewmodel`), drawn at the camera's own `viewmodelFovY` and in front of the world, so it never goes into a wall it is held against.
- **Characters crouch and ride.** `crouching` shortens the capsule to `crouchHeight`, feet kept, and it stands only with room overhead; a character on a moving or turning body is carried by it (`groundVelocity`, `groundSpin`). Protocol version 11.
- **Particles show textures.** An emitter's `texture` replaces the soft disc, read as a sprite sheet played over a life or at a rate; `stretch` streaks a particle along its velocity, and `spin` turns one.
- **Sound.** `AudioRolloff::Inverse` fades as 1/distance, still silent at `maxDistance`; a looping clip goes back to its `loopStart`, read from the wav's own loop, so an intro plays once. Cooked sounds bake again (`COOKER_VERSION` 13).
- **The nearest shadows.** Past the shadow budget, spots and points keep their shadows by `Light::shadowPriority`, then by nearness to the camera.
- **A two-GPU laptop draws the game on its discrete GPU.** On Windows the game and the editor ask NVIDIA's or AMD's driver for it themselves; on Linux, Getting Started names the variables that choose it.
- **No missing-camera warning on the first frame** of a game whose behavior makes its camera in `onStart`.
- **Docs:** which headers a behavior includes, and the names other engines lead one to guess; that a stereo clip needs a mono copy to play at a position; and, for work on the engine, where `RenderView`'s members are named and that every texture unit is spoken for.

## 1.0.4

What games built on the engine kept writing for themselves, made the engine's.

- **An ocean.** An `Ocean` component raises wind-driven waves from a real sea spectrum (JONSWAP, shallower where `depth` is set) on every surface whose material is `waves`. The GPU moves the water and `OceanSurface` answers gameplay by the same sum, so what floats rides what is drawn, on every end of a networked game. Ripples down to centimeters for the light, foam that lingers behind crests, foam where the water meets whatever stands in it, and surges - ridges of water gameplay rolls across the sea. `OceanSystem` builds the sea once a tick and once a frame for the renderer and gameplay alike; a behavior reads it as `ocean()`, and the Ocean card says when water rests off the ocean's height.
- **Networking.** `NetSession::sendMessage` sends the server what must arrive - a move, a name - once and in order, as a `PlayerMessageEvent`; `InputMap::setPayload` carries a few bytes beside every command; `NetLocal` keeps what each end runs itself off the wire; a client may make entities of its own while it plays, and runs them, and what sits under a `NetLocal`, as it would offline (`simulates(scene, entity)`); `NetSession::worldTime` is the server's clock at what a client draws, and inside a tick that tick's own. A player holding still costs a third of what they did on the wire. A game can join from its own menu.
- **Characters.** `knockbackDrag` lets a character carry a shove, `climbing` holds it on a ladder or a rope while gameplay sets it each tick, and a collision says how fast its bodies met (`CollisionEvent::speed`).
- **UI.** `UISlider` and `UIToggle`, opacity that fades a whole subtree, shadowed text, and labels pinned in the scene's own view.
- **A player's files.** `playerRoot(game)` is where a game keeps its player's files, and `readOwnFile` / `writeOwnFile` read and write them; keys rebind and are kept (`InputMap::rebind`, `saveBindings`, `loadBindings`); a project's own fonts bake as it starts; graphics presets (`withPreset`) cap the project's look at a quality tier rather than replacing it.
- **For behaviors.** `findBehavior<T>`, `findEntityWithBehavior<T>`, `findNamed`, `findOrAdd`, a ray onto the level, `damp`, `generateRing`; particle bursts, spawn boxes and emitters that go once spent. Every behavior due to start is bound before any of them starts.
- **Rendering.** A transparent surface casts a shadow as deep as it is opaque, and a decal's clear surround casts none; a lamp's glow in fog no longer shows squares; the sky's lighting bakes in a third of the time (37 -> 13.5 ms) and keeps pace with a time-lapse sun.
- **The engine's splash** carries its notice at the foot of the screen.
- **A hosted server ends with its game** on Linux, as it already did on Windows.
- **A scene field holding the wrong kind of list or object fails the load**, naming its entity and component, as a wrong number or string already did, rather than loading empty.
- **The installers verify their downloads** against the release's `SHA256SUMS`, and so need it: they install releases from 1.0.4 on.
- **CI runs when asked**, from GitHub's Run workflow button; a push starts nothing, and a version tag builds before it releases.
- **`vkm` tries a download again** when the server fails it, up to four times, rather than failing the build on one bad answer.

## 1.0.3

Rendering, measured against current practice and brought up to it.

- **A sky after Hillaire (2020).** Multiple scattering and ozone, a sky drawn live every frame, and aerial perspective: distant geometry fades into the same air (Sky > Aerial Perspective scales it). One sun lights the scene and the sky, so Sun Intensity is gone and Sun Light Intensity sets both; the sun disc is the light's own size and brightness, and stars come out at twilight. A moving sun no longer hitches a frame.
- **Daylight defaults.** A light haze, a ground of albedo 0.3 below the horizon and one stop more exposure give the sky and sun daylight's balance. A project that sets its own exposure keeps it.
- **ACES is the default tonemap** (Hill's fit), with AgX beside it. Bloom glows only past a sunlit white, and bloom and the MSAA resolve follow the exposure.
- **Shadows.** Every light's bias is in shadow texels, so one pair holds at any range; point lights get soft shadows from their Source Radius; the atlas sizes each tile to what it covers (256 MB at 4096, down from ~400) and gives shadows to the lamps in view. A scene's stored biases now read as texels - re-check any you set.
- **Indirect light that stays out of closed rooms.** The irradiance volume bakes in bounces from an empty grid, so a sealed room holds no sky light and light through a door bounces around it; reflection probes are lit by it. A dragged volume bakes once it holds still.
- **Lights and materials as their references have them.** Reflections no longer count Fresnel twice (dielectrics were up to twice too bright at grazing angles), area highlights are no longer dimmed twice, and point and spot lights are spheres of their Source Radius. Glass keeps its reflections, leaves glow from behind, clear coats sit smooth over bumpy bases, and mirrored instances draw right side out.
- **Double-sided materials**, imported from glTF and set with the material editor's Faces dropdown.
- **Fog, particles, decals, AO.** Every shadowed light scatters through fog by its shadow; particles fade softly where they meet the scene; decals take the floor's indirect light; ambient occlusion follows XeGTAO.
- **Glossy bumpy surfaces stop sparkling at range**: the cook folds a normal map's lost detail into its roughness map. Re-import a model to pair its maps.
- **Material previews light like the scene** - its sun, sky, tonemap and exposure - and refresh when that light changes.

## 1.0.2

- **A new world grid.** Thin lines that stay readable from any height. Its three switches in Render Settings are the axes: each draws its line, and every two draw their plane - X and Z the ground, all three every plane.
- **One axis palette** - X red, Y green, Z blue - for the gizmos, the navigation axes, the inspector's fields and the grid alike.
- **An orthographic view.** The view bar, View > Orthographic or Numpad 5 switch it; a click on a navigation axis snaps to an orthographic view down that axis, and turning the view returns to perspective. The grid lies in the plane facing such a view.
- **New views:** Wireframe, Lighting Only and Albedo; Roughness and Metalness now show the textures, not only the authored values.
- **View > Show** turns each kind of gizmo on or off, remembered per project. Probes, volumes, decals and emitters can now be clicked to select, and a selected UI element is outlined.
- No more triangles in the viewport's corner or blinking in the bottom panel's.

## 1.0.1

- **Every release comes built with GCC and with Clang**, on Linux and Windows alike, each bringing the compiler it was built with: GCC 15.2 or Clang 21.1. The installers take GCC; `VKM_COMPILER=clang` before them takes Clang.
- **The editor builds your game.** New Project, File > Build Scripts and Package Game run vkm, their output in a new Build tab, and a project whose code was never built is built as it opens - no terminal needed.
- **Building the engine uses a pinned compiler** when none is named, so what you build is what ships.
- New projects get their `.gitignore` from the one list of what the tools generate.
- CI builds, tests, packages and uses all four SDKs on every push, and caches compiles between runs.
- `CONTRIBUTING.md` says how to build, test and send a change.
