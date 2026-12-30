# Changelog

Notable changes to vkmEngine, newest first. Each release is tagged `vX.Y.Z`.

## 2.1.0

Levels get a weather, an AI agent of yours can work with you in the editor, and what took a workaround in a game takes a field or a line. The picture is truer and takes less memory. A project of 2.0.0 moves over with `vkm update`, and **Breaking** near the end names what needs a look.

- **Weather**:
  - A level outdoors gets a weather. Pick one in the editor under **World > Weather**, or ask for one in code with `WeatherSettings`. A scene without one looks and costs as before. The page is `docs/weather/using.md`.
  - Presets from a clear sky to a storm, a hurricane, snow, a blizzard and a sandstorm, and a value for each of their parts. It glides from one to the next.
  - It can change by itself, by the chance that a level gives each preset: **World > Weather > Changes by itself**, `Environment::weatherChances` in code.
  - In the editor it moves while you edit.
  - **Clouds** drift over the procedural sky, shade the ground and glow at sunset. They close before it rains, and the rain stops before they open. A sky that is an image gets none, and its sun shines on in the rain. A rainbow stands opposite a low sun.
  - **Rain** runs from a drizzle to a downpour that hides the street. None falls through a roof. It wets the ground, fills puddles that mirror the lamps, draws rings on open water, and drips from edges.
  - **Snow** falls, whitens the ground and lies up to a meter deep: it drifts, runs up to walls and caps roofs. Whatever moves leaves its tracks in it, and they fill again.
  - **Ice** closes a still pond first and a lake later, and the open sea never. What floats is borne up onto it, and you can walk on it when the Water has a static Rigidbody and a solid Collider of its mesh. **Create > Water** gives a new pond both, and a pond of 2.0.0 needs them added.
  - **Fog** and the air that rain, snow and wind fill are one: lit by the sky and the lamps, and kept out of houses.
  - **Wind** bends plants whose materials have a Sway, carries smoke, fires and fountains, and turns the sea rough and white. It goes up to a hurricane's.
  - **Lightning** lights the clouds and the scene, and its thunder comes as late as its sound takes.
  - **You hear it**: rain on the roof over you, wind, thunder near and far, and steps in snow. How loud it is stands with the scene's acoustics, and 0 is for a game that plays its own.
  - **Online**, every player sees and hears the weather of the server, also one who joins in the middle of a storm.
  - **For a game's code**: `weatherAt` tells a behavior what falls on a place, what wind blows there and how wet or white its ground is, and `waterAt` how far a water is frozen over. `LightningEvent` and `WeatherChangeEvent` say when lightning strikes and when a change begins. `WeatherForecast::atOnce` begins a match in its weather.
  - **Known limits**: rain falls through figures and plants, and the wind makes the sea rougher and whiter but raises no higher waves. The page names them.
- **AI agents**:
  - An AI agent of yours can work on your game with you, in the editor. The page is `docs/editor/agents.md`.
  - An agent works in the project that you have open: it finds and changes what is in the scene, builds the code, plays the game and looks at it. What it changes in the scene are steps that you can undo.
  - You talk to it in **Window > AI Chat**. The window shows what it says, each thing that it does and what it asks you.
  - Claude Code runs there as it is, with your own login. It has to be version 2.1.335 or later, and on Windows it takes Windows 10 1809 or later. ChatGPT's Codex, Gemini, Copilot, OpenCode and any other agent that speaks the Agent Client Protocol can be used too.
  - Below your words stand the model and the effort of your agent, and what is left of its memory and of your limits, as far as the agent tells them.
  - An agent that runs outside the editor gets the same tools through `vkm mcp`.
  - Nothing listens until you turn it on, under **Preferences > AI Agents** or with **Start** in the AI Chat. It then stays on until you turn it off, and only programs on this computer reach it. The engine holds no key and calls no server.
- **Prefabs**:
  - A placed copy has values of its own in its behaviors. The card marks each one, and **Revert to Prefab** takes it back.
  - You can add things to one copy: create them there, or drag them onto a part. **Apply to Prefab** gives them to every copy. One that is a copy of a prefab itself, such as a ready-made torch, has to be unpacked first. When the prefab loses the part that such a thing hangs on, the thing goes under the copy's root, and the log says so. In the open scene it stays where it stands. In another scene its place then counts from the root, so look at it there.
  - A link from a prefab to something outside of it stays with the copy that has it. **Save as Prefab** and **Apply to Prefab** cut it before.
  - Undo takes back **Save as Prefab** and **Apply to Prefab**, their files too.
  - A prefab that you drop stands on the floor with the mesh of its root, as a mesh does. **Revert All** also takes back what was changed on a part that the prefab no longer has.
- **Behaviors**:
  - A field can name a thing of the level, such as the door that a lever opens: `EntityId opens;` and the row `VKM_F(opens)`. Pick it from a list, or drag it there from the Hierarchy.
  - In a behavior, `push(target, impulse, at)` pushes a body at a point, so a shot, a kick or a blast spins what it hits.
  - `playAnimationThen(hit, stand)` plays a clip once and fades into another as it runs out.
  - A number with the range 0 to 1 is a slider, and `VKM_F_COLOR(gold, "tip")` gives a color picker to a color whose name does not end in `color`.
- **Light that is kept, in probes, volumes and lightmaps**:
  - Walls hold the soft light of an irradiance volume. A closed room beside a lit one is dark, and one volume can hold a house and its yard. Let such walls stand along the world's axes, as some light still goes through one at a slant.
  - Lamps cast shadows in the light that a probe or a volume keeps. A lamp behind a wall no longer lights the next room, unless its Shadows are None.
  - Probes and volumes show only what never moves, and water. A door or a crate that stood in a room when its probe was taken stayed in the reflections for good.
  - A neon tube lights a volume without stripes.
  - A new reflection probe begins with Falloff 0, so the sky no longer shows along the foot of a closed room's walls. Let its box reach to the middle of the walls, the floor and the ceiling. A probe that you have keeps its Falloff, so set it to 0 for the same.
  - A polished floor in a room mirrors an open door to the sky as sky.
- **The picture**:
  - `Mesh::color`, **Color** on the Mesh card, multiplies the color of the material, so one material serves things of every color. It may change in every frame, as for a flash at a hit, on a mesh that has Movable on.
  - Coarser copies belong to the mesh, and whatever draws the mesh uses them. **Coarser Copies** on the Mesh card says how many there are, and each is drawn from where nobody sees the difference.
  - **Create > Effects** has a campfire, a torch, smoke and an explosion. Each comes into your project as a prefab with its pictures and sounds, so you can change all of it.
  - `ParticleEmitter::follow` says how much of the way of a moving emitter its living particles go along. The flames of the ready-made torch have it, so somebody can carry the torch.
  - A particle that gives off light is no longer lit by lamps besides, so a fire's own lamp does not burn out its flame. An `Alpha` particle with an emission is darker in the light than it was. One near a surface fades over its Softness and not over its whole size, so a flame keeps its foot on the ground.
  - A follow camera that a wall pushes onto its character leaves the character out of the picture. Its shadow stays.
  - Smoke behind glass is seen through the glass.
  - A normal map is as strong on the ground and in a decal as on a mesh.
  - A wet, bumpy surface has no small hard glints far away any more.
  - A grading strip is always read as a table of colors, whatever its import settings say.
  - Water with a Waterline foams round whatever solid stands in it, a post and a wall alike.
  - A polished floor shows the wall beside a thing, where it showed a pale ghost of the thing or a hole of sky.
  - A decal far off is no longer grainy.
  - A debug line that lies on a surface is whole at a low render scale.
- **The window and the screens**:
  - A game can be Windowed, Borderless or Fullscreen. Borderless fills the screen and stays there while the player uses another monitor. The game goes on at its full rate meanwhile. In a menu, a third option of the Fullscreen setting is Borderless, and a menu with two stays as it is.
  - With `UIElement::fit`, a text is as large as its words, and a row or a column as long as its children. `size` is then the margin around them.
  - A menu fits a screen that is narrower than it was made for, such as 1024x768, where the settings of both examples lost the first letters of their labels. `UICanvas::referenceWidth` says how wide a canvas needs its view to be, and in a narrower one all of it is drawn smaller. It is 0 until you set it, and a canvas then looks as before.
  - A level that is played alone begins as the player first sees it. It stands still and silent behind the splash or the loading screen.
- **Characters**:
  - A `CharacterEye` on a first-person eye follows the stance smoothly, on every end of an online game.
  - A character that falls as a ragdoll is its bones alone: its own capsule touches nothing meanwhile.
  - Nobody hangs in a gap, is drawn into a sharp corner or is held up under a steep roof. A character stands over a gap a little narrower than itself, and can walk and jump off it.
  - Its feet stay on a stair of up to 60 degrees at a run, and a jump pad or a blast throws it however fast it runs.
  - One that carries another on its head can walk to every side.
- **Movement and physics**:
  - What only an animation moves is drawn as smoothly as the camera, its size too. It stood still for two or three frames and then jumped.
  - A trigger hears of every body that crosses it, however fast. One made of a mesh hears of everybody who walks through it, where it missed many.
  - A body under a parent that shrinks to nearly nothing waits, and stands where it was once the parent has its size again. It was thrown far away, or lost. While the parent stays below about 1/2,900 of its size, a `Dynamic` body hangs in the air.
  - Gravity goes up to 30 m/s2, and so does the pull on a single body (`gravityScale`).
  - A trigger of boxes or capsules that a behavior or a clip swings hears each body that it passes. One made of a mesh can still miss a slow body.
  - A fast body tells of each loose one that it flies through, such as a crate or a character.
  - A body keeps its turn under a parent that is scaled more along one axis.
- **Online**:
  - Everybody sees the same door and the same platform at the same place, also where they are parts of a prefab that stands in the scene, and nobody is pulled back on a platform. The parts of a prefab that is made in play each computer still moves for itself. A shot from moving ground is judged from where its shooter stood on it.
  - A player hears why the conversation ended: `NetEnd::GivenUp` is new, for one whom the server does not have any more, and who has no place in the server's next level gets `Declined` and no longer `ServerClosed`. The log names the file when two copies of a game differ in a prefab that is made in play.
  - A part of what a player drives, such as a gun, answers `isMine()` and gets the player's keys.
  - A menu that pauses the game keeps the keys off the player online too. A player who comes back as a new character looks the way that it was put to face, once the old one is destroyed.
  - A ball or a crate that rolls no longer jumps ahead when a player first touches it, and two players who push each other on a moving platform are not drawn into one another.
- **Memory**:
  - A level's texture pages hold what it has and no more, where about half of them was empty.
  - Baked light takes the memory of the lights that a level bakes: for the sun alone, two bytes a texel in place of five.
  - A world without a sun gives back the sun's shadow maps, 256 MiB at the default resolution, and a terrain with few plants takes little room for them.
  - A game's server reads no picture's pixels and no sound's samples. Paintball's takes less than a third of what it took.
  - A graphics card that is full says so in the log, with what helps, in a shipped game too.
- **Waits**:
  - At a game's first start one large program compiles in 1.7 s in place of 7.7.
  - Behind the loading screen the ground comes sooner.
  - A new export of a model cooks only what it changed: one rock of a set of six took 37 files, and takes 6.
  - An unwrap for baked light goes on through an export that does not touch its mesh.
  - A first look at many files is far quicker: 1,000 files took 17 seconds and take less than one.
- **The editor**:
  - Effects play while you edit.
  - A game's screens stand faint over the scene until you select one or double-click a control of it. A click goes through them to what is behind.
  - What you select shows its shape, whatever **View > Show** hides.
  - What you make or drop at a wall stands in front of it, and **Drop to Ground** no longer lifts a crate that has another on top of it.
  - Things that you copy together name each other's copies. A joint that was copied with its crate held the first crate.
  - **From Folder...** makes a material of each set of images in a folder.
  - The previews stand on a lighter stage, so dark things show, and a character shows its front in its own colors.
  - The list that a field takes an entity from says what each entity is in.
  - One Enter too many after **Create** or **+ Add** opens the list, where it took the first row unseen.
  - When you drop a changed model, picture, sound or font on the editor again, it says what becomes of it.
  - A model that you drop lands where you look, and not in the middle of the world.
  - A new Water in the editor lies a little over what is below it.
  - **Create** makes a cylinder.
  - A long tip stands on several lines.
  - When scripts are loaded again, no behavior is reported missing that only a deleted entity had.
  - A window behind another tab comes to the front when you pick it in the Window menu, where it was closed.
  - A new lamp stays under a low ceiling, and a new shape no longer stands on top of itself.
  - After a save that was refused, because the file had changed outside the editor, an undo builds a deleted copy from the prefab as it is now, and Recover says that the file changed.
  - A second editor on the same project leaves the first one's copy against a crash alone.
  - The Inspector says a prefab's note once. A closed card takes less room, and the row of a file shows the file's name.
  - The grid key brings back the lines that it hid in this project, not those of another one.
- **The Assets window**:
  - The tile of a mesh shows its material, where most were gray, and the tile of a prefab with a character shows it posed, with what it holds. All pictures are drawn anew once.
  - The coarser copies that the cook makes of a mesh are listed only when you search for them.
  - It no longer slows the editor down in a large project, and the first picture of a session stops no frame.
- **The Console**:
  - On Windows its Build view shows the lines of a build. Every line was empty there.
  - It follows new lines also when one is wider than the window, and the button that counts the new ones leads down to them.
  - A build's output stands in letters of one width, so a compiler's arrow points at the right place.
- **Saves, files and tools**:
  - A save reaches the disk at once, so a power cut a moment later no longer takes it.
  - A game can be renamed and its players keep their saves: before you rename it, write its old name as the **Player Folder** in **File > Settings** (`playerFolder` in `project.json`).
  - A game can bring a shared library of its own, such as a store's or a voice chat's. The recipe is `docs/recipes/bring-a-library.md`.
  - A choice that this engine does not know in a project, a material or a player's settings is reported with its file and its field.
  - A name in a scene, a prefab or a behavior's field that this engine does not know is reported once, with its file, its field and its entity.
  - A save of `project.json` keeps what this engine does not know inside a block, such as `render`, and a value that it cannot read.
  - A copy of an engine's file that a full disk or a killed editor cut short is made again.
  - On Windows a save is tried again, for a quarter of a second at most, while another program holds the file open.
  - The manual has a page with every value and every map of a material's file.
- **`vkm` and the installer**:
  - `vkm run` opens a game as its player left it, fullscreen or in a window. Until the player has chosen, it opens in a window.
  - `vkm new` that fails or is stopped leaves no half-made folder behind.
  - On Windows, Ctrl+C stops what `vkm run` and `vkm edit` started, and closing one window of `vkm run --players` lets the server and the other games end by themselves.
  - The Windows installer leaves each `%NAME%` in your PATH as you wrote it. A PATH that an earlier installer has already changed stays as it is, because nobody knows what it was. The uninstaller also works for a user whose folder has letters outside ASCII.
  - The SDK says which Linux it runs on: one with glibc 2.35 or newer. So does the page that offers the download.
- **The examples and the templates**:
  - LEVELS in Light the Town shows the medal times of the level under the pointer.
  - The ball of a new project stays on its floor. It rolled off after a minute of Play, and an error followed.
- **Breaking: what you must do**:
  - **Move your project to this engine.** The editor asks when you open it: choose **Update and Open**. In a terminal, run `vkm update` in the project's folder. Until then its code does not build.
  - **Open your scenes and prefabs as they are.** The points below name the few that need a look. A scene that 2.1.0 has saved does not open in an older engine, as its format is 6.
  - **Wait for one cook.** Every asset is cooked again at the first start.
  - **Update both ends of an online game.** The protocol is 22, so a new build does not play with an older one. Give a part of a placed prefab that every end works out for itself, such as scenery that moves by the clock, a `NetLocal`. A gun on a character that stands in the scene needs one too. A menu that lists every `NetEnd` gets one row, for `GivenUp`.
  - **Move a scene's old fog into its weather.** `Environment::fog` and `FogSettings` are gone, and the log names an older scene's `fog` as a field that nobody knows. Where its `enabled` was true, write a block `weather` in its place, inside the scene's `environment`: `fog` = the cube root of (the old `density` / 0.2608), so 0.49 for the old default of 0.03; `fogHeight` = `height`; `fogFalloff` = 1 / `heightFalloff`, or 1000 where that was 0; `fogColor` = `albedo`; and `fogIndoors` = 1 for a fog that fills rooms too, as the old one did. `anisotropy` and `maxDistance` have no successor. Under a procedural sky a thick or a high fog hides the sun now, so look at the light of such a level: a lower `fog` or a smaller `fogFalloff` brings the sun back. From any other scene just take `fog` out.
  - **Take out what uses the `LOD` component, which is gone.** The meshes keep the copies that their `.import` lists. What you set by hand is lost: a distance, a bias, another mesh as a level. The log says only `Unknown component key 'LOD'`, once for each file. In code, delete `LOD` and `ecs/component/render/lod.h`. For a mesh that your code makes, put the coarser meshes into its `levels`, near to far, each with its `drawnFrom` in meters.
  - **Put a lamp into a room that was lit only by light from next door.** It is dark now.
  - **Turn off Movable on what never moves,** under **Mesh > More**: the walls, the floors and the furniture. A mesh counts as movable until you do, so an older level may be lit as if it had no walls. The card of the probe or the volume says how many meshes it leaves out. A game says nothing.
  - **Lower the opacity of a see-through material whose map is itself opaque.** It hides the smoke behind it now. Of two panes, one behind the other, the nearest counts.
  - **Look at ground and decals whose material has a `normalScale` other than 1.** Below 1 their bumps are slightly stronger, and above 1 weaker.
  - **Look at a level that has a probe or a volume, and a sky whose Intensity is not 1.** The Intensity scaled all the light that they keep, that of the lamps and the sun too. It scales the light of the sky alone now, so in a night level with a low Intensity the lamps light the walls around them more than before. A game that changes the Intensity in play sees it a second or so later, and no longer at once.
  - **Put a floor that you made of a solid Collider on a Water on an entity of its own.** Such a Collider is the water's ice now, and is there only while the water is frozen over. The one of a `Dynamic` body stays solid.
  - **Look at a pool or a fountain whose Waterline is above 0.** Its walls foam now, where some did not. A Waterline of 0 keeps it clear.
  - **Look for a fallen character by its bones.** While its ragdoll is active, no cast and no overlap finds its own capsule, and its controller stands still. The bones are on the layer `Ragdoll::BONE_LAYER`.
  - **Turn down Wind on an emitter that stands indoors.** The wind carries every particle that has drag.
  - **Look at rows and columns with a Relative Size along them.** Such a share counted twice, so half came out as a quarter. It counts once now. If you had made up for that, write the share that you want.
  - **Expect more hits, if small things of yours fly fast.** A body that flies through a loose one within a tick brings an `onCollisionEnter` and a `CollisionEvent` for each. It pushes nothing and is not stopped, so a shot stays a `cast`.
  - **Make a corridor wide enough for two,** if two players are to pass in it: 1.2 m for two characters of 0.6 m. The wall took one of them in before.
  - **Look at a start scene that waits before it loads the next one.** Its seconds no longer pass under the splash, so the player sees them.
  - **Make a jump pad as narrow as a stair's step a trigger,** as who runs down can pass over a solid one.
  - **To throw a character, add to its speed** and do not set it.
  - **Put what your game sends out of a screen that stands in a level by itself.** Such a screen, and all that is in it, is each player's own and is not sent to who joins. An error in the log names what is not sent.
  - **Package a game once that links a library of its own.** `vkm package` now also names a library that needs Microsoft's C++ runtime, and on Linux one that is asked for by its whole path, because a player's computer may lack them.
  - **Record hashes of your own again,** as a box at rest may lie some bits elsewhere.
  - **Drop what your game wrote around the engine:** a switch of the capsule under a ragdoll, an easing of a first-person eye, a sum for a push, a character that hides itself from its near camera.
- **Breaking, in code that reaches further inside**: these have new names or forms.
  - `SceneChange::setSplashShows` is `setSplashCovers`. `SceneChange::Opened` takes a bool, and `OpenEnd` is gone.
  - `Prefab::isInsideInstance` is `isPrefabPart`.
  - `Prefab::instantiateInto` takes the slots in place of `Rebuild`, and `Prefab::reloadComponent` returns nothing.
  - `ComponentSerializer::save` and `load` of a `ScriptComponent` take a `Namer` and a `Resolver`.
  - A `BehaviorFieldVisitor` of your own needs `field(const FieldInfo&, EntityId&)`.
  - `LOD::levelName` and `LOD::distanceSpanning` are `AssetName::level` and `MeshAsset::distanceSpanning`.
  - `ComponentSerializer::saveShape` is `shape`. `Prefab::overridesToJson` takes an `EntityNamer`, and `overridesFromJson` an `EntityResolver`.
  - `MemberJob` is gone, as a `FrameJob` is made of two methods of its owner. `ResourceManager::swap` and `epoch` are gone.
  - `UICanvas::scaleIn()` takes the size of the view, where it took its height.
  - What the engine alone reads stands in `assets/engine/` of its folder, and `assets/README.md` says what each folder is for. A tool of yours that read one of those files finds it there, some under a new name.
- **For who works on the engine itself**: a library's tests run in its own repository alone, and more than 700 tests that nobody would miss are gone. A build folder that you made before still builds the libraries' tests, until you configure it once with `cmake -U 'VKM_*_BUILD_TESTS' build`.
- **The libraries**: vkmPlatform 1.1.0, vkmPhysics 1.1.0, vkmNetwork 1.1.0, vkmAudio 1.1.0, vkmOpenGL 2.1.0, vkmLog 1.0.1 and vkmTest 1.0.1.

## 2.0.0

The engine taken apart and put back simpler. Physics, audio, the network's transport, the platform and the test harness are libraries of their own beside vkmLog and vkmOpenGL. New are water from a pond to a spectral sea, baked shadows for fixed lights, decals that lay a material's roughness, metal and normals too, a character that crouches, slides and lies prone, footsteps and settings screens with no code, hosting from a game's menu, and a start that never shows black. A behavior is written one way, the editor works as other editors do, and every frame does less for the same picture. Games need porting: **Breaking**, at the end of this entry, says what each must change.

Does the 2.0.0 that you installed have no `docs` folder? Then it is the first one, of 24 December 2026, which this one replaces. Install 2.0.0 again, and for each game you built with the first one delete its `build` folder and run `vkm build`. Both say 2.0.0, so the engine cannot tell an old module, which would read wrong memory.

- **Light and shadow**:
  - A fixed light's shadows bake into lightmaps (`Light::shadows` set to `Baked`), the sun's too. The bake runs a little each frame beside the game, saves nothing, and redoes only what a fixed mesh, material or light changed. The lightmaps also hold how much of the sky each place sees.
  - Lamps that never light the same place share a channel, so a level can hold many, within the 256 lights of a frame. A place takes up to four.
  - `BakedLightSettings::detail` sets how fine the baked shadows are. The cook makes the lightmap coordinates, for fixed meshes of any size.
  - Live shadows take one filter, three texels wide (Castano). A light's size softens its baked shadow, and no longer its live one. With `softShadows` off, what moves under the sun casts a hard shadow.
  - A frame holds 256 lights. Past them it keeps the suns and the baked ones first, then the live ones nearest the eye.
- **Water**:
  - A `Water` on an entity with a `Mesh` makes it water: a lake, a river, a pool or the sea, each at its own level. It takes its share of the scene's waves and ripples, runs at its `flow`, and reaches as deep as its `depth`.
  - The sea is spectral: a Fourier transform of the scene's `WaveShape`, drawn on the GPU and answered by the same sum on the CPU, so a float rides the waves drawn. Its crests sharpen and foam.
  - A behavior's `waterAt` says which water a point is in and how its surface moves. A `Buoyancy` body floats on it by the face it was set down on, stands up again when bumped over, and a river carries it.
- **Decals** lay a material's color, roughness, metal and normal map. They land on see-through surfaces too, `color` tints one material for every use, and `landsOn` picks scenery, what moves, or both. `instantiateOn` in a behavior puts a mark where something hit, which goes along with what moves, and `keepNewest` caps how many stay. The materials laid share the room for their maps: with 2K maps two are drawn whole, up to eight at 1024 texels a side and up to 32 at 512, and the log says when maps are drawn smaller.
- **The picture**:
  - Color grading by a lookup table (`gradingLut`, `gradingStrength`): a strip graded beside a screenshot in any image editor. Render Settings starts one.
  - A lowered render scale is enlarged along edges and sharpened (Lottes), and the UI stays sharp.
  - Two tone maps: ACES, the default, and Hable's filmic curve.
  - Levels of detail fade into each other, and plants take their mesh's coarser levels with distance. Grass and bushes fade out as they near their layer's draw distance, where they popped in and out.
  - An `Outline` rims a mesh in one color, through walls if asked.
  - A viewmodel's parts shade one another: ambient occlusion where they meet, and under the sun the shadow of each with `castShadows` on. The world takes none of it. The body with `AllButEye` casts its shadow on the world, and under the sun not on the viewmodel.
  - A material with `boxMapping` lies on what never moves as the world runs, so walls and floors built of pieces show no seam between them. On anything else it goes with the object, as before.
  - Screen-space reflections trace only near-mirror materials. A rougher one keeps its probe.
  - Bodies and rigs are drawn where they are at the moment of the frame, so they move smoothly at any frame rate.
  - Gone, as no project used them: screen-space shadows, planar reflections, depth of field, area lights, particle ribbons and triggers, anisotropic and height-mapped materials, and three tone maps. What no project tuned is a constant.
- **Cameras**: a `FollowCamera` turns around a character with no code. It pulls in at once only where its own way meets a wall, holds through a post that passes, eases back out from rest, and can `glide` in from where it stands. It glides over what a character's feet meet, such as an edge, a stair or a landing. A camera's `zoom` narrows its view and slows the look alike, and one with `takesPlayerFov` draws at the field of view the player chose.
- **Characters**:
  - A character stands, crouches or lies prone: `wantedStance` asks, `stance` says. It gets down at once, and rises as far as there is room above it.
  - It can slide from a crouch (`slideRequested`, `slideSpeed`), and be shoved. The speed coasts: `moveInput` only turns it, and the ground's grip and `coastDrag` slow it.
  - Each move is the game's choice: `canCrouch` is on; `canGoProne`, `canSlide` and `canBeShoved` are off.
  - A stair of up to 45 degrees is walked up and down on the ground, however narrow its treads, as long as each riser is within `stepHeight`. An edge met aslant, or beside a wall, is climbed too. `stepClimbTime` is how long the whole `stepHeight` takes, and a run climbs faster.
  - A step that moves is climbed as it goes: a boat, a deck under way or a crate its walk shoves.
  - Its feet do not slide: a walk goes at the speed asked, and a loose deck or crate under it stays where it lies.
  - `measuredSpeed` says how fast the character goes, `groundEntity` what it stands on, `airborne` that it is in the air for good, and a `LandingEvent` how hard it landed, at every end of a networked game.
- **Physics**:
  - A belt or a moving walkway is a body with a `surfaceVelocity`: its surface runs along itself and carries what lies on it, a character too.
  - `teleport(to)` in a behavior puts an entity somewhere else, with everything below it: at rest, awake, and drawn as a cut at every end, with no trail of particles. The player's camera turns with it.
  - A `Joint`'s `holdHertz` says how fast its `holdTorque` brings the angle back.
  - A stack set down with gaps settles where it comes to rest. 16 crates of 20 cm that may sleep stand, or 36 of 1 m.
- **Animation**:
  - `playBySpeed` picks the clip for the character's speed and stance from the `Animator`'s `speedClips`. A clip's `naturalSpeed` paces it, so the feet do not slide.
  - `playAnimation` fades to a clip, and can pace it to last the seconds you give. A behavior may ask for it in every tick: a clip that plays goes on, and one with `AnimationEnd::Hold` stays on its last pose.
  - `overlayPose` lays a clip's first frame over whatever plays, such as arms around a rifle. `BoneAdjust::aimed` points a bone along a direction, and a `BoneAdjust`'s `weight` eases it in and out.
- **Sound**:
  - Walls and rooms shape what is heard. A sound behind a wall comes through quieter and muffled, and opens up through a doorway. A hall rings where open ground stays dry. The scene's Acoustics settings turn it off or scale it, and a source can opt out.
  - Footsteps and landings need no code: a `GroundSound` on the ground, or a terrain's `groundSounds` for each painted layer, `Footsteps` on the character, and a `footstep` marker in its clips.
  - A project names its buses (`soundBuses`, `defaultSoundBus`), such as Music and Effects. A sound names its `bus`, and the player sets each bus's volume.
  - A loop that loses its place to louder sounds waits in silence and plays on from where it was.
  - `playFlatSound` plays a sound with no place, as a menu's click. A source set to `playOnStart` also starts behind a menu that pauses the game.
- **Input**:
  - A project lists its actions in `project.json`'s `actions`, edited in Project Settings. Keys and buttons bind by name: "Space", "Left Shift", "Left mouse".
  - `rebindOnNextPress` binds the next key that is pressed, and Escape gives up. A key that another action holds changes places with the one it replaces. The runtime keeps the player's keys in `controls.json`.
  - Every command carries the active camera's view.
- **What a player chooses is kept** in the player's own folder and used at the next start, over the project's settings: the volumes, the mouse's speed and inverted look, the field of view, the window, vertical sync, the frame cap, the quality and each option under it, and choices of the game's own (`choices` in `project.json`, read by `choice(name)`). The tiers are Performance, Low, Medium, High and Max. A behavior reads them with `playerSettings()` and changes them with `setPlayerSettings(chosen)`. A packaged game opens fullscreen until its player picks a window.
- **Screens**:
  - `UI::button`, `slider`, `toggle`, `choice` and `textField` build controls in a `Style`'s look, and `UI::column` and `UI::row` lay out their children (`ecs/ui_build.h`).
  - A settings screen needs no code: a `UISetting` ties a control to one of the player's choices, a `UIKeyBinding` button rebinds an action, a `UITab` shows its page, and a `UIHint` says what is under the pointer. A Defaults button calls `setPlayerSettings({})`, and `input().resetBindings()` for the keys.
  - A canvas that `pausesGame` stands the world still and frees the cursor. Its `toggleAction` opens and closes it, and `openMenu` and its `backAction` step from menu to menu.
  - A `UIStats` shows what the game lists in its `reads`: the frame rate and its 1% and 0.1% lows, the frame's, the CPU's and the GPU's time, the latency from reading the input to showing its picture, the ping and the loss.
  - `UITextField` takes typed text up to its `maxLength`, `focusField` gives it the focus, and `onSubmit` hears Enter. `UIText::capitals` draws capitals. The font has the letters of Europe's Latin alphabets and of Vietnamese.
- **Networking**:
  - A game's menu hosts: `net().host()` starts the game's own server beside the game and joins it. `net().connect(address)` takes the address as the player typed it, a name too, and no frame waits for either. The port is the project's `netPort`, unless the address names another.
  - `NetSchema::replicate<T>(NetSchema::Predicted)` makes a component of your own predicted, such as an ammunition count: the player's end changes it at once, and a tick the server saw otherwise runs again.
  - `net().send(PlayCard{card, target})` sends the server a reflected struct that must arrive, and `said.as<PlayCard>()` reads it there. It gives nothing for bytes that are no whole one, whatever a player's program sent. An `EntityId` in it arrives as the server's own entity.
  - What a behavior makes with `spawn`, `instantiate` or `instantiateOn`, such as a spark, stays on its own machine, on a server too, and is there once, also where a corrected client runs the tick again. `instantiateShared` makes what every player sees.
  - A new player's `FollowCamera` starts out looking the way `instantiateShared` put their character.
  - What the server says of an entity shows in the frame that draws its tick, so a shot is seen with the pose it left from.
  - `worldTick()` is the same number at the server and at a player's own end in the tick that runs their press, so both draw a shot's spread alike. `isSimulated`, `isMine` and `command` answer for another entity too, such as the player who holds a gun.
  - Played alone, a game seats its player as a server does: the callback of `onSpawn` runs once for each world, and a message sent comes back as its `PlayerMessageEvent`. So one code serves a game played alone and together.
  - A player joins from any scene, such as a menu, and is told which one to load. A server takes its players to the next scene too, and waits for one that is still loading.
  - A lag is made up for alike at every tick rate from 4 to 480, up to the project's `maxLag`: a shot is judged where its shooter saw the target.
  - A shot that takes time to arrive is judged alike: call `net().rewind(shooter)` in every tick it flies, as Paintball's `Ball` does. So a shooter leads a runner by what their own screen shows, and whoever is behind cover by then is not hit.
  - Two copies of a game play together only when their `version` in `project.json` is the same, and they replicate the same types and fields.
  - A replicated component may have `double` fields, and integers of 16 bits, such as a `PlayerId`.
  - `net().letDrive(player, entity)` gives a player another entity to drive, such as a new character or a kart, and `net().playerOf(entity)` says who drives one. `onSpawn` needs one function: what a leaving player drives is destroyed.
  - The server's log says why a player is refused, and from what address, unless it is only full. It names an entity too large to send, and warns when a player is given one that does not replicate.
- **Scripting**:
  - One way to write a behavior: it derives from `Behavior<T>` and registers through its own `VKM_BEHAVIOR` block, and `VKM_GAME_MODULE()` writes a module's entries.
  - The common things are one call: `pressed`, `held`, `released` and `axis` read input, `after` and `destroyAfter` wait, `get`, `tryGet` and `has` reach another entity's component too, `findNamed`, `findPart`, `findInScene`, `forEachPartWith` and `forEachBehavior` find, `cast` and `overlapSphere` ask the world, `alongView` steers by the camera and `setCamera` changes to another, `onClick`, `onChange` and `onSubmit` hear a control, and `setText`, `setHidden` and `openMenu` change a screen.
  - The log names once what `findPart` or `findNamed` did not find.
  - `carried<T>()` keeps a value from world to world, such as a run's time. `playTime()` counts the seconds since the player first saw the world, and `isCovered()` says whether a screen still covers it.
  - `readOwnFile<T>` and `writeOwnFile` keep a reflected struct in a file of the game's own. A missing or damaged one reads as its defaults, and a damaged one is kept beside the new one, as `progress.json.damaged`.
  - A field may be a list (`std::vector`), a `PrefabRef` or an `AssetRef` of any asset. The Inspector adds and removes a list's elements.
- **Debug drawing**: `debugDraw()` draws lines and shapes into the world from a behavior, a system on any thread or the editor, for a frame, a tick or some seconds. The editor shows colliders, contacts, the rays the ear casts and more with it. A shipped game draws none.
- **Starting and loading**:
  - Shaders compile behind a live loading screen, so no start shows a black window.
  - The loading screen shows the engine's mark, the game's and the scene's names and what is under way. The step at work shows how far it is. A game gives its own picture, one for each scene if it likes (`loading` in `project.json`).
  - A world is covered until it is ready: its light is baked, everything its colliders and water need has loaded, and what its first frames draw has been drawn once. Nothing falls through a floor that is not there yet. What a game adds or moves after that holds nothing up.
  - A prefab that a behavior's `PrefabRef` field names loads its assets with the scene, so its first spawn reads no file.
  - A world that is ready while the splash still shows is first drawn as the splash fades out, so the splash runs smoothly on a weak graphics card too.
- **The editor**:
  - It navigates, selects and drags as other editors do: orbit, pan and dolly, frame the selection or, with nothing selected, everything, without turning the view, look from above with +X at the right, snap, Alt-drag a copy, range-select, reorder, and copy, cut and paste between scenes. It works at any size, from centimeters to kilometers.
  - With several entities selected, an edit gives the others only the number you changed, so a new X leaves each its own Y. A drag of a UI rectangle, adding a component or a behavior, removing a component, Unparent and a drag in the Hierarchy act on all of them, each as one undo step. The Scale tool has a box in its middle that scales every axis alike.
  - The box around a selected entity holds the meshes below it too, so a prefab's root shows what it is made of.
  - Edits in Project Settings and Render Settings are undo steps, as those in a scene are.
  - Unsaved changes survive a crash, those of the project's settings too, and a crash of the game in Play no longer takes the editor's settings, its keys and its recent projects with it. A project that opens names each other scene whose changes wait to be recovered. A save does not write over a scene or a `project.json` that changed outside the editor before it has told you. A material or a terrain that changed outside is read again, and one Undo brings back your edits.
  - A mesh, a texture, a material and a clip open in windows of their own, and any panel floats out of the main window. Edit a Copy makes a model's own material a file of the project.
  - One Console holds the log, the errors and the build, which **Stop** ends.
  - A file dropped from the desktop is imported, an asset drops onto the Hierarchy, and a tile selects the entities that use it. A prefab instance applies, reverts and unpacks from its card, and its file is renamed and deleted from its tile. A rename reaches every scene, prefab, placed instance and behavior that names the file.
  - **Save as Prefab** on an instance makes a second prefab, where it wrote over the instance's own. **Apply to Prefab**, on the instance's card, does that now. Both save the changed materials and terrains that the prefab uses, and name what it referred to outside itself, which a prefab cannot keep. A prefab that you place has the turn and the scale of its root. It stood unturned and at scale 1.
  - A font that is imported is one of the project's at once, as an undo step, and a UI Text picks among those, so its text is in the packaged game too.
  - Scenes can lie in folders under `scenes/`: Open Scene and the project's settings list them too.
  - Create makes a sea, water, UI controls on the scene's canvas, and a trigger. Ctrl+G groups the selection. F2 renames, and a click elsewhere keeps the name as Enter does. The Hierarchy's eye and lock act in the editor alone. A scale given to an entity scales its collider's parts too.
  - Levels of detail, the parts of a collider, the startup logos and the fonts are edited in place, and Render Settings previews a quality tier.
  - In the Animation panel, the button of an entity without an animation adds one, where a click on it did nothing. A key lands where you let it go, and the last one can be pulled past the end, which makes the animation longer.
  - **View > Show** starts with everything on: every marker, and the colliders, contacts, bounds and skeletons too, also in a project that you have opened before. Turn off what you do not want, or the lot with **All**, and the project keeps it so. Decals and emitters have a row each, and a collider made of a mesh is drawn by its edges.
  - While the game plays, the view shows the game and nothing of the editor but what you turn on under View > Show meanwhile, until you eject.
  - The ground's grid shows on the ground of a new scene and on a floor that lies in it. It was there and could hardly be seen.
  - The Inspector and the settings draw a row for each reflected field, with the range and tip of its `VKM_F`. An override is marked on its own row. An input action is picked from the project's, a UI Text takes several lines, and a behavior's asset or prefab field takes what is dropped on it, as a component's does.
  - A color's swatch and hex code are what the screen shows, and a code is typed as the screen has it. So the swatches and codes of lights and materials, and a light's marker in the view, read lighter than before, though nothing in the world changed: what is saved is the same linear light.
- **New projects and tools**:
  - `vkm new` makes a project with a camera, a sun, a floor, a ball and a cube that spins, so what `vkm edit` opens is what `vkm run` plays. `-t` starts from an example.
  - An installed engine carries its manual in `docs/`. The README of a project made from an example links the same pages on the web, where its links led nowhere.
  - `vkm update` moves a project to this engine, and warns of each setting in `project.json` that it cannot read.
  - `vkm package` puts the server beside a game that takes players, as `<name>-server`, so its menu hosts from the package too. It knows such a game by its `vkmSetupNetwork`.
  - `vkm bench` times a packaged game's views against the budgets its `bench.json` states, and fails a view over them. Its report gives the frame thread's work, the GPU's time and the latency, says which build it measured, and fails when an asset did not load. A `BenchViewEvent` tells the game which view begins.
  - A program that crashes leaves a report beside its log, which says what happened and which functions were running. The log has the program's name, such as `vkm_runtime.log`, where the editor and the game shared one `log.log`. A packaged game writes both in its player's folder, `~/.local/state/<name>/logs/` or `%LOCALAPPDATA%\<name>\logs\`, where its log lay in the game's own.
  - A game built on an installed engine keeps its debug info. So a debugger stops at a line of your code and shows its values, and the address in a crash report leads to a line. `vkm build` also writes `build/development/compile_commands.json`, from which a code editor learns how your files are compiled. `docs/recipes/when-something-goes-wrong.md` says how to use each.
  - `vkm_runtime` takes `--windowed`, `--bench` and `--view`, which shows a debug view in place of the picture. A screenshot named `.rgb` is the frame's bare rows.
- **Examples**: Light the Town, a game for one player, and Paintball, for two to four online, take the place of the four old ones. Their READMEs walk through how each is made.
- **The libraries** are repositories of their own under `modules/`, each with its own changelog, and each works without the engine: vkmLog, vkmPlatform (the window, input, threads), vkmAudio, vkmNetwork (the transport), vkmPhysics and vkmTest at 1.0.0, and vkmOpenGL 2.0.0, which was vkmGL. No engine header names GLFW or the system.
- **The license** is the vkmEngine License 2.0, for the engine and every library. A packaged game carries each license in `licenses/`, those of the compiler's runtime too, and GCC's say where their source is.
- **The docs** are new: the engine on one screen in `docs/README.md`, a page for each part, a recipe for each common task, one page of every feature, and a tutorial, `docs/getting-started.md`.
- **Tests and the build**: each test is a ctest of its own, on Windows as on Linux, and each library's suite runs with the engine's. FreeType, ImGui's demo and all of basis_universal but its BC7 encoder leave the build.
- **Faster**:
  - The frame thread does less, and the thread pool more. The draws' sort keys, the particles' billboards and order, bodies drawn between ticks, islands of bodies and particle emitters are worked out on every core, with the same result on any number of them.
  - Draws are sorted by program before material, and the depth prepass draws meshes of many materials in one go.
  - All decals on opaque surfaces are one draw, where each was a draw of its own, and one that stands still costs the frame thread only a compare.
  - A layered material's maps, a terrain's ground among them, take up to a third less video memory.
  - The shadows of what is fixed under the sun are kept. A moving camera draws only the strip it uncovers, and a mesh that moves only its own place.
  - Particles that cover much of the screen draw at half size, and a probe's face draws only what it sees.
  - A reflection probe costs only the pixels near its box. Every lit pixel tested the box of every probe.
  - A first start, with nothing cached, compiles its shaders on several of the driver's threads, in less than half the time that one takes.
  - An attached source with nothing to play, a frame without particles and an offline game's network session cost next to nothing.
  - A server does nothing that only a picture needs: it makes no meshes and no plants for the ground, culls nothing, makes no particle, and keeps no image of a texture in memory. The game of a player who hosts runs beside it, on the same computer.
  - Precompiled headers, less debug info and tests compiled at `-O1` take 43% off the compiler time of building every target of the engine with GCC. A change to one component rebuilds only the files that use it, in a game too.
- **Fewer hitches**:
  - Work done before it is needed - sending assets to the GPU, a light's bakes, a terrain's chunks and plants - shares one small budget a frame in play. What each kind costs is learned on the player's machine, so on a slower one it takes more frames, not longer ones. `vkm bench` reports the most each kind spent in a frame.
  - Room for meshes, textures and objects is made before it runs out, and what a world will draw is made behind the loading screen.
  - A game's own font goes to the GPU before a text first shows it. It went up whole in that frame.
  - What a frame leaves unused is let go or kept in video memory. A graphics driver moved it out after some minutes, and held the frame that did it. A scene's fog, water and lightmaps, once it no longer needs them, are freed one texture a frame, when the GPU is done with them.
  - The editor looks for changed shaders on another thread. It did so in a frame, once a second, in play too.
- **Fixed, bodies**:
  - A fast body no longer passes through a thin floor or wall in one tick.
  - What strikes a thin wall or floor made of a mesh stops at it. One up to 10 cm thick drew it in and held it there, such as a crate on a deck of planks or a player at a sheet of metal.
  - A body whose colliders sit away from its entity's origin turns about its center of mass.
  - A body asleep wakes when the scene's gravity changes, and when what it lies on or hangs from is destroyed, moved or changed: a post under a plank, a static body moved by code, a collider of another shape, a terrain dug away, a joint removed. It slept on until the game called `Rigidbody::wake`.
  - A collision's point, normal and speed are those of the contact that struck hardest. They were the first contact's, which could be one that barely touched.
  - A collider made in play from a mesh still loading holds the ticks until the mesh is there, so nothing falls through it.
  - A clip that moves a `Kinematic` body gives it its velocity, so a lift carries what stands on it.
  - A ragdoll's bones weigh what those of a person do. Its skin is drawn where its bodies are, at a scaled character's size too, and a second rig on the character, such as a bow in its hand, plays on by its own clip.
  - A dynamic body under a parent scaled to 0 on an axis waits, and goes on from its place once the parent has a size again. Its `Transform` was no number after one tick, and the body was gone for good.
- **Fixed, characters**:
  - A slope is walked at the full speed asked for. It was slower the steeper the slope.
  - A character stays on the ground over a crest and down a stair, where it fell from step to step, and climbs a curb exactly as tall as `stepHeight`.
  - A character that runs over a low edge or onto a ramp keeps its speed.
  - A character that stands still goes on hearing its triggers. Its body fell asleep.
  - A wide character finds ledges, ceilings and steps as a narrow one does.
  - The vertical part of `moveInput` changes nothing.
  - Two alike worlds no longer drift apart by the order in which their characters were added.
  - A character stands still on a slope it can stand on, and walks across one without drifting down it. It crept down a slope steeper than its friction held, up to 4 cm a second.
  - A character that runs onto a curb or a ramp at a sprint stays on the ground. The bounce that turned its run upward counted as a throw: at 9 m/s a 12 cm curb threw it 1.4 m high.
- **Fixed, light**:
  - A new lamp or spot hangs 2 m above the floor that you look at and lights it at once, the spot straight down. It lay in the floor, too weak to see by day. A light turned into a spot shines too, where its cone had no width.
  - The first bake of a world's probes waits for its meshes and textures, and a probe that was moved is captured again a second after it rests.
  - Of more than 32 reflection probes the nearest are shown, and of more live lights than a frame has room for the ones nearest the eye. It took the first ones made.
  - Every light that reaches a place lights it. Past 64 over one place the rest went dark there, in squares.
  - Bloom glows alike at any exposure and any resolution, and a glow keeps its shape as its light moves, where its edge crawled. In a window wider than 800 pixels a small light had faint copies of itself beside it.
  - A lamp close to a wall lights an irradiance volume alike wherever along the wall it hangs, and so does a spot's narrow beam wherever it falls. The volume took too much or too little of the wall's light, by where the light stood.
  - The log names the first mesh with `movable` off that moves, changes, hides or shows in play, as each time the level's baked light is made again. It named none, and said nothing of one that a game hides.
- **Fixed, the picture**:
  - A plant has as many parts as it is given, where it had eight at most, and a layer grows as many plants as its density asks.
  - A layered material's arrays keep the size of its largest map, and a terrain's layers follow the texture filtering setting.
  - Level ground is lit as level up to the edge of a ditch or a bank. It was lit as a slope along a strip one cell wide.
  - An effect's particles are the same whatever other effects play, and from GCC and Clang alike.
  - A `Stretched` particle lies along its flight from wherever it is seen. A spark that flew off into the distance was a dot, and one that came past the eye was drawn beside its own path.
  - Smoke that drifts past a light takes the light over its whole puff. It flared white as the middle of the puff passed the light. Two puffs at one depth no longer trade places from frame to frame.
  - See-through parts of one model blend by where each of them stands, in the editor's pictures of it too. They went by the model's origin, so a far pane could be drawn over a near one, and two at one distance could swap from frame to frame.
  - Clear glass lets the light through: a `Transparent` material's `transmission`, and the map of it, thin its shadow, a baked one too. It cast the shadow of a wall.
  - Glass with a `thicknessFactor` of 0 shows what is behind it in its place. That was shifted as by half a meter of glass, so give glass that should shift it a thickness.
  - The glow of a lamp in the fog no longer flashes as the camera moves. It swelled and shrank as the fog's cells passed the lamp, and flashed white where the middle of one met it. A far lamp of a short reach, a narrow beam, a lamp close to a wall and a thin shaft of sunlight no longer blink.
  - A fog set to scatter wholly forward is drawn at its limit, where it drew a fault.
  - A ray through the screen passes through what is under the cursor however far the camera is from the world's origin.
  - A frame with no active camera shows the game's UI over black. It showed the sky behind it, turned as the last camera had it.
- **Fixed, networking**:
  - A value that changed and went back, a component that was taken off and an entity's end show as the server has them. Each could show wrong for about a round trip.
  - A client's own character is not corrected on a connection that loses nothing.
  - A correction eases the picture from where the player last saw it, also when several snapshots come in one frame, as at a low frame rate. The player's character, its camera and what it pushes jumped back by all that they had moved in a round trip.
  - When more moved than one packet holds, every entity gets its turn. One made late in a full scene could wait for ever, and a player who joined a large world was told one packet of it for each round trip.
  - What is made just after something was destroyed shows once and stays. A client could make and destroy it again and again for a round trip.
  - A body farther than 512 meters from the world's origin replicates where it is.
  - No forged packet can turn a joining client away. A client and its server also compare the prefabs their scene uses.
  - Joining by a name does not hold the frame while the name is looked up.
  - A body inside a prefab that is placed in a scene falls and swings at a client too. It hung still there.
  - A body that the server makes `Static` in play, such as an arrow that sticks in a wall, stands where the server stopped it at every player's end. It hung short of its place, and whoever joined later saw it where it was shot from.
  - A platform or a lift that an `Animation` moves is where the server has it on every player's screen, and can be ridden. Each client played the clip from its own start, and its player fell off.
  - `vkm run --players` waits for its server however long it takes to start.
  - A server no longer warns that its scene has no camera and no ear. It shows no picture and plays no sound.
  - On Linux a server whose terminal is closed says goodbye to its players, as one that Ctrl+C stops does. The signal ended it at once.
- **Fixed, scenes and assets**:
  - A reference to an entity inside a prefab instance, such as a Joint to a body in it, was lost on every load. A scene keeps it now.
  - Apply to Prefab changes every other instance in the open scene at once, and each keeps its own overrides. They showed the old prefab until the scene was opened again, and an Apply from one of them wrote the old values back. An Apply over a prefab that another program changed is refused once.
  - Saving an instance whose prefab did not open, or did not build, wrote an empty prefab over the file. It is refused now.
  - An override of a field that the prefab's file does not have, as in one that an older engine saved, was dropped by the next load. It applies now.
  - A save lost what the project could not find at that moment: a material's missing map, the assets of a behavior whose module was not loaded. It keeps the names now, and an asset slot shows the name of what was not found.
  - A field of the wrong shape fails the load, naming the entity and the component. It loaded as nothing, and the next save wrote defaults over it.
  - A warning about `project.json`, an `.import` file or the editor's settings names the file, and the log names each key of `project.json` and of an `.import` file that the engine does not know.
  - A chain of entities is as deep as memory allows. It was cut at 32.
  - A `.hdr` image 8 or more texels wide is decoded whole, and a sky's image no longer holds the frame that names it.
  - A model or an image that would read past its data is refused, naming the file.
  - The log says what of a model is lost: a file it names that is not there, the colors of its vertices, a map on a second set of texture coordinates, and an image that should stay sharp.
  - A model with a vertex whose normal or tangent has no length is lit there as its face is. The triangles at it were white, and the bloom made a ball of light of them.
- **Fixed, cooking and tools**:
  - A model with a part that does not cook is not cooked again at each load, and a cook waits for its files however long one takes.
  - A level of detail made in the editor and the one a cook on another machine makes are the same bytes, and so is a font cooked on Linux and on Windows. A marker moved in a clip's settings cooks the clips and the levels of its file again, and no full mesh.
  - **From Folder...** lists every folder under `assets/`, however deep, and knows the names of more sets of maps, such as `_diff`, `_nor_gl` and `_arm`. It goes by the last such word in a name, so a rough wood's color is no roughness map. It takes no normal map for DirectX, whose bumps would be dents. The log names each image it left out, and a folder with no map makes no material, where it made a blank one.
  - A color image without alpha is fully opaque once compressed. Some of its blocks came out a little see-through, which showed as small squares on glass.
  - The editor and `vkm cook` can cook one project at once.
  - The installer refuses to run twice at once, and replaces an engine only once the new one is in its place. Root can install the engine in a container, and a game's archive no longer names the user who packed it.
  - On Windows a game in a folder past 260 characters finds its own files.
  - A game whose title holds a `:`, a `?` or another character that Windows refuses in a file's name packages there, and keeps its player's settings. Its files and folders leave the character out, and the window shows the title as you wrote it. A title with a `/` packages on Linux.
  - On Linux a game packaged from a clone of the engine no longer takes a library from the folder it is started in, such as a stray `libm.so.6`.
  - On Linux `vkm package` refuses a game whose own code links a shared library that the package does not carry, and names it. It used to pass, and the game ran on your computer alone.
  - `vkm new -t <your project>` leaves the project's Git history behind and keeps its own `.gitignore`. A push from the copy went to the first project's repository.
  - A clone without its submodules or without Git LFS's files is told what to run before anything is downloaded or built. `install.sh` says that `xz` is missing before the download.
  - On Windows the engine builds from a clone on a PC that has no compiler of its own.
  - On Windows `vkm` takes a project of any name, in any folder. It stopped at a name that the system's code page lacks.
  - `vkm` refuses a path that does not exist. It took the project around it, so a mistyped name built or cooked the project you stood in.
  - `vkm serve` and `vkm run` that are told to stop, as by a service manager, stop their program too and wait for it, so a server says goodbye to its players. It ran on without them.
  - On a Linux without the C library's headers a build that fails says what to install. It stopped at `features.h: No such file or directory`.
  - A shipped game writes no frame rate to its log, which held a frame at each write.
- **Fixed, the rest**:
  - Animation: a fade that begins in the middle of another starts from the pose shown, and one back to a clip still fading out goes on from where that clip is. A rig of more than 1024 bones imports.
  - Sound and screens: a source set to `playOnStart` starts while the game's own pause holds the time. A second click in the frame of the first is a click.
  - The window: on Linux a game no longer hangs now and then as it opens its window. A fullscreen game whose monitor is unplugged takes another one, where it was left a framed window in the corner. A minimized game draws no more frames than the display shows, where it could run as fast as the computer can.
  - What is put, grouped, pasted or dragged under a parent scaled to 0 on an axis keeps its place, its turn and its size. It vanished, and its numbers with it. What is scaled to 0 itself keeps its turn when it changes parents.
  - Scripting: `get<T>()` of a component that the entity lacks, and `add()` of one that it has already, turn that behavior off, with an error that names both. They ended the program, the editor too.
  - A component added to an entity that is gone lands on no other, and the log says so. In a shipped game it went to the entity that had taken its place.
  - The editor: Stop puts every entity back under the id it had at Play, so an undo goes on working, and each terrain back as it was. A dropped model is placed only in the scene it was dropped in.
  - The editor: undo of a delete works when a prefab was saved or applied since, and in play whatever the game made since. What was deleted stayed lost.
  - The editor's numbers: a field at zero reads 0.00, never -0.00, and one that "nan" or "inf" is typed into keeps its number. A rotation reads as the angles that turn least, so a half turn about Y is 0, 180, 0, where it read as 180, 0, 180. Near a quarter turn about Y the angles could be another rotation's, and an edit then turned the entity to it.
  - The editor's view: the Scale tool's handles follow a turned entity in World space too, where it grew along another axis than the one dragged. A thing with an axis scaled to zero takes the clicks on it, and what is dropped on it, and no longer every click in the view. With nothing selected, a click on the axes in the view's corner turns about what you look at, where it went to the world's origin.
  - A glass material looks like glass in its window and on its tile, where it was a solid white ball, and the window says when nothing shows through its `transmission`, because its type is not `Transparent`.
  - GCC's -O3 vectorizer compiled some code wrong. Every target that GCC builds, a game's module too, vectorizes as at -O2.
  - On Windows, a program that GCC built no longer ends now and then as one of its threads does. The compiler's runtime destroyed a thread's `thread_local` objects after it had freed their memory, a game's own too.
  - `Random::range` and `Rng::nextInt` over all of `int`, or more than half of it, draw from the whole range.
  - A GPU that cannot hold the engine's shaders is refused at the start, with a message that says why.
- **Breaking**: what to change in a project made for 1.0.15. A scene, a material or a prefab of one entity that still holds a gone field loads. The log names the field once, the next save leaves it out, and what took its place starts at its default. So port a file before you save it, and read the Console as each scene opens.
  - **To begin**: 1.0.15's `vkm new` made a project whose world is built in code, by `vkmBuildScene`, and 2.0.0 does not call it. So open such a project in 1.0.15's editor first, save its world as a scene, and name that as the `entryScene`. Installing 2.0.0 took 1.0.15 away: unpack its archive from the releases page anywhere, and its editor runs from there. Write each font in the `fonts` of `project.json` as its file alone, before the update or after it: an entry that the engine cannot read is named, and stays in the file. Then `vkm update`, or **Update and Open** in the editor, moves the project to this engine, as does setting `"engineVersion": "2.0.0"` in `project.json`. Then build it, as a host refuses a module built for another version. CMake 3.28 or newer is needed. Once the Console is clean, save each scene and prefab. An engine checkout runs `git submodule update --init --recursive`.
  - **Prefabs**: a prefab with children, as 1.0.15 saved it, is refused, and its instances stand empty in their scenes. Delete the old file in your file manager, make the prefab again on an entity of the file's name, and use Save as Prefab: its instances fill again. Or edit the file: add 1 to each entry's `parent` and set the file's `version` to 4. A prefab is saved as version 6 and a scene as version 5, which 1.0.15 cannot open.
  - **The project**: `project.json` keeps only what the project changed, and its `description` is gone. The runtime and the server refuse a project that names no `entryScene`.
  - **The editor's own preferences** start afresh, and the first cook bakes every asset again.
- **Breaking, assets**:
  - A project's `library/` folder and a scene's `assets` list are gone. Delete `library/` once you have carried over what the next points name. `vkm clean` then deletes what 1.0.15 built and cooked, which nothing reads any more. An asset is named by its file under `assets/`. What a model, an image or a sound was named by stays its name.
  - A material no model brings is a `.material` file. Each recipe in `library/materials/` holds one as its `source`: save that object as a `.material` under `assets/`, and pick it where the old name stood: on a `Mesh`, and in the Terrain window for the layers and the plants of a terrain. An error that a name such as `rock:body` names no material means one of those places.
  - A model's own materials are read from the model again. One that you changed in the editor goes back to the model's values, and the log does not say so: save its recipe's `source` as a `.material` too, and pick it on each `Mesh` that shows it.
  - What an import sets differently is in an `.import` file beside the art (`docs/pipeline/importing.md`). 1.0.15 kept it in the recipes under `library/`, so carry over an image's `wrap`, `filter` and `generateMipmaps`, which is `mips` now, a clip's `rig` and `markers` (`docs/animation/using.md`), and the `ratio` of a coarser mesh, which is an entry of its model's `lods`. An image that no model brings repeats past its edge, where it was clamped: give one that must not `"wrap": "clamp"`.
  - The generated cubes, spheres and materials are gone, and so is every name that is no file's. **Create > Cube** and the other shapes put a file for each into `assets/meshes/`: pick that in its place. Where many entities show one, write its name, such as `assets/meshes/cube.glb:mesh0`, over the old one in the files of the scenes and the prefabs. The shapes have no ring: a flat cylinder is the nearest.
  - `project.json` lists a font by its file alone, where an entry had a `name` and a `file`, and a `UIText` names it by that file too. The engine's own font has no name now, and 1.0.15 wrote `"font": "ui:roboto"` into every text that used it. Such a text draws nothing, and the log says so, so make it `"font": ""` in each scene and prefab.
  - A sound loops whole: a wav's own loop point is not read, and `loopStart` is gone.
  - **Create > Effect** and the engine's explosion, campfire, torch and smoke are gone. One that a project already has is the project's own, and is ported as its other prefabs are.
- **Breaking, fields in scenes, prefabs and code**:
  - **Hiding**: `Mesh::visible`, `UIElement::visible`, `UICanvas::visible`, `Decal::enabled` and `Light::enabled` are gone. `Hidden` on an entity hides it and all under it, and `setHidden` adds or removes it. What an old field hid shows until it is hidden again.
  - **`Light`**: `castShadows` is `shadows`, which is `None`, `Live` or `Baked`. The `Rect` and `Disk` types are gone with `areaWidth`, `areaHeight`, `areaRadius` and `twoSided`. Such a light loads as a directional one, so make it a point or a spot with a `sourceRadius`. `shadowBias` and `shadowNormalBias` are the engine's own now.
  - **`Decal`**: `opacity` is `strength`. A decal lands on scenery alone, so set `landsOn` to `All` for one that should also mark what moves. It lays its material's roughness, metal and normal map too.
  - **`CharacterController`**: `crouching` is `wantedStance`, set to `Stance::Crouched` or `Stance::Standing`. `crouched` is `stance == Stance::Crouched`. `knockbackDrag` is `coastDrag`, with `canBeShoved` on. `walkSpeed` is `measuredSpeed`.
  - **`Rigidbody`**: `supported` is gone, and `supportBody` is the body it stands on, or none. A character's body never topples and never sleeps, whatever its `freezeRotation` and `canSleep` say: take the `CharacterController` off to let it tumble. A `Kinematic` body's velocity is measured from how it moved, where the game wrote it: give a belt that stands still a `surfaceVelocity`, and put a body elsewhere with `teleport`.
  - **`Ragdoll`**: it holds its `root` and `bones`, and its `boneLayer` is gone: the bones are always on the second collision layer (`Ragdoll::BONE_LAYER`), so put nothing else there. Build it again.
  - **`PhysicsSettings`**: `solverIterations` is gone, and `subSteps` says how finely each step is solved. Contacts play out a little differently, so try again what you tuned by hand. A replay or a recorded hash from 1.0.15 does not hold.
  - **The smallest and the farthest body**: a box's half size and a capsule's radius are at least 1 cm, where they were 1 mm. The physics' world reaches 1 km from the origin along each axis (`Physics::MIN_SIZE`, `Physics::MAX_EXTENT`).
  - **The strongest gravity**: the pull on a `Dynamic` body, the scene's `gravity` times its `gravityScale`, is at most 20 m/s^2 (`Physics::MAX_ACCELERATION`), where it had no limit. Past that the physics leaves the body out, so it hangs still, and the log names it.
  - **Bodies made of a mesh**: the physics takes no `Dynamic` body with a mesh or a terrain part. It hangs still, as the log and the Collider's card say, where it fell and passed through every floor made of a mesh. Make level geometry `Static`, and fill what falls with boxes (**Fit to Mesh**, which makes one box of a mesh that is a box, where it made sixteen).
  - **`Animation`**: its tracks are `position`, `rotation` and `scale`, where they were `positionTrack`, `rotationTrack` and `scaleTrack`. A track's `setEasing(...)` is its field `easing`, `getValue` is `valueAt` and `getDuration` is `duration`. Its keys are its `keyframes`, each with its time `t` and its value `v`, where `getTimes` and `getValues` gave them.
  - **`ParticleEmitter`**: `ratePerMeter` is spelled with `er` at its end, where it had `re`, so rename the key in each file before you open it. `burst` stays the number you saved, and the engine no longer sets it back to 0. It fires once as the emitter appears, unless `burstOnStart` is off. A behavior that wrote a number into `burst` to fire again now sets `get<ParticleEmitter>().bursting = true`. `maxParticles` is gone: an emitter holds what its rates, its lifetime and its burst give, at most 50,000, and the log names the old key once and passes over it. The `Ribbon` way to draw is gone, and such an emitter loads as `Billboard`; `Trail` draws a strip behind each particle.
  - **`LODLevel`**: `maxDistance` is `fromDistance`. The entity's `Mesh` is the nearest level, and each `LODLevel` says how far off it begins. So take the first level out, which is that `Mesh`, and give each other one the distance of the level before it: renaming the key alone brings every level one step too late.
  - **The UI**: `UIButton::eventId` is gone, as a behavior hears a button by its entity. `UICanvas::scaleMode` is gone: a `referenceHeight` of 0 draws a canvas at its own size. A `UIChoice` stops at its last option, where it went round to the first.
  - **Probes and volumes**: `ReflectionProbe::intensity` is gone, and its `resolution` is the project's `probeResolution`. An `IrradianceVolume` has one `spacing`, in meters, where it had `resolutionX`, `resolutionY` and `resolutionZ`: its probes stand at most that far apart, so a larger box has more. An old volume loads at 2.5. For a grid as fine as before, divide each side of its box by the old count along it, and set `spacing` to the smallest of the three. The `intensity` of a volume is gone, and so is the `bakeVersion` of both.
  - **Looks that are gone**: a camera's `focusDistance`, `dofAmount` and `dofMaxBlur`; a material's `anisotropy`, `anisotropyDirection`, `heightScale` and `heightTexture`; the sky's `rayleigh`, `mieG`, `aerialPerspective`, `moonTilt`, `moonAngularRadius`, `starIntensity` and `starDensity`; the fog's `resolutionX`, `resolutionY` and `resolutionZ`; and the components `PlanarReflector` and `ParticleTrigger`.
- **Breaking, water**:
  - The `Ocean` component and a material's `waves` are gone. Create > Sea makes the sea, or give the sea's mesh a `Water` with `waves` 1, `ripples` 1 and `depth` 0. The waves are the scene's, in `Environment::waves`.
  - The `Ocean`'s `foam` and `waterlineFoam` are the `Water`'s `foam` and `waterline`.
  - Its wind, its fetch and the rest that shaped its waves go into `waves.shape`, with its `calmRadius` and `stillRadius` beside it. `calmCenter` is the `Ocean` entity's X and Z.
  - Its `waveCount`, `shortestRipple`, `foamColor` and `detailScale` have no place now.
  - In code, `ocean()` and `findOcean` are `waterAt(point)`, and an `OceanSample` is a `WaterSample`. An `OceanSurface` is a `WaveSurface`, and an `OceanSurge` is a `WaveSurge` in `waves.surges`. A surface's `reach(rest)` is `fadeAt(rest)`, and its `farthestReach()` is `maxDisplacement()`. Its `withoutSurges()` is gone: copy the surface, and set the copy's `surges` to `{}`.
- **Breaking, the project's `render` settings**:
  - Gone are `probes`, `screenShadows`, `gtaoRadius`, `gtaoIntensity`, `gtaoPower`, `ssrMaxRoughness`, `ssrMaxDistance`, `bloomStrength`, `bloomThreshold`, `bloomKnee`, `bloomRadius`, `adaptBrighter`, `adaptDarker`, `cullMaxDistance`, `cullMinPixels` and `textureFiltering`.
  - The tone maps are `"ACES (filmic)"` and `"Hable (filmic)"`. A project that names another draws with ACES.
  - The tier `Ultra` is `Max`. `Performance` is new and the first, so a tier your game saved as a number reads as the one below it. Every other tier draws at full size. High smooths edges with 2 samples and Max with 4, half of what High and Ultra took: a `UISetting` with `AntiAliasing` lets a player choose more.
- **Breaking, input**:
  - List every action in `project.json`'s `actions`, or in Project Settings, where `InputMap::define` was called: `"Jump": ["Space"]`, `"Move/Right": ["D", {"bind": "A", "scale": -1}]`. An action no one listed is never pressed.
  - `input().pressed("Jump")` is the behavior's own `pressed("Jump")`, and so are `held`, `released` and `axis`. They read the tick's command in `onFixedUpdate` and the frame elsewhere. `input().command()` is `command()`.
  - The engine sets each command's view from the active camera and keeps the player's bindings, so `setView`, `saveBindings` and `loadBindings` are gone. `struck()` is `rebindOnNextPress(action)`.
  - A key is a `Platform::Key`, where it was a GLFW number. `InputBinding::key` and `InputBinding::mouse` make a binding, where `InputSource` was named.
  - While the cursor is disabled, the pointer moves by the mouse's own steps, without the desktop's speed and acceleration, so a movement of the hand turns a look as far however fast it is made. Set the sensitivity of your looks again.
- **Breaking, a game's module and its behaviors**:
  - `VKM_GAME_MODULE()` writes the entries every module has, where `vkmModuleEngineVersion` and `vkmRegisterBehaviors` were written by hand and `registerBehaviors` was called.
  - `vkmSetupNetwork` takes a `GamePlayers&` where it took the `NetSession&`. It has the session's `onSpawn`, and its `spawn` is `instantiateShared`. Give each player an entity that nobody else drives, or the server refuses the join. An empty second function of `onSpawn` destroys what the leaving player drives, where it did nothing.
  - `vkmBuildScene` is gone: the world is the scene that `entryScene` names, or what a behavior in an empty scene builds in its `onStart`.
  - A behavior derives from `Behavior<T>`, which was `ReflectedBehavior<T>`. The class under it is `BehaviorBase`. Its block opens with `VKM_BEHAVIOR(...)` in place of `VKM_REFLECT_BEGIN(...)`, which also registers it. Any other reflected struct keeps `VKM_REFLECT_BEGIN`.
  - Include a behavior's header in one of the module's `.cpp` files, or it is not registered.
  - A field that names an asset is an `AssetRef` that holds the asset's handle: pass it where a handle is asked, where you called `resources().find(ref)` or read its `name`. One that names a prefab is a `PrefabRef`.
  - A behavior has new calls of its own, such as `pressed`, `held`, `axis`, `cast`, `after`, `camera`, `choice`, `teleport` and `isAuthority`. Inside a behavior each hides a free function of that name, and a field of yours of that name hides the call. The template's field `axis` is `spinAxis` for that reason.
  - In `onUpdate` a moving body's `Transform` is where the frame draws it, a little past its last tick, and a position set there is kept as a teleport. Steer a body in `onFixedUpdate`.
  - A contact's hook, such as `onCollisionEnter`, runs at the start of the next tick, before its `onFixedUpdate`. It ran once a frame, after `onUpdate`.
  - `loadScene` and `restartScene` bring the next world under the loading screen, where they changed worlds at the frame's end. The old one plays on until the next is there, and a second call that it makes, such as the `restartScene` of a player who dies, replaces the first. The new one plays for a moment before the screen lifts, as it does under the splash. So let an enemy that hunts wait while `isCovered()` is true, and count a clock that the player sees by `playTime()`.
- **Breaking, a behavior's calls**:
  - `render()` and `projectRender()` are `graphics()`, with `settings()`, `set()` and `project()`. `withPreset` is the player's choice: `chosen.graphics.setQuality(tier)` on a copy of `playerSettings()`, given to `setPlayerSettings(chosen)`. `set()` asserts on a value the renderer does not take.
  - `window()` is a `const Platform::Window*`, where it was a `WindowManager*`: it only reads, and its `getWidth()` and `getHeight()` are `width()` and `height()`. The window's mode, vertical sync and the frame cap are the `window` of `playerSettings()`. The cursor's mode is set by `input().setCursorMode(Platform::CursorMode::Disabled)`. `requestClose()` is the behavior's own `quit()`, and `saveScreenshot(path)` is on `graphics()`. `renderResolutions()` and `renderScaleFor()` are gone: a menu offers the picture's size, in percent, with a `UISetting` on `RenderScale`.
  - `input()`, `clock()` and `net()` return small handles, `GameInput`, `GameClock` and `GameNet`. A function of yours that took an `InputMap&`, a `Clock&` or a `NetSession&` takes one of those.
  - `findEntityWithBehavior` and the free `findBehavior` are gone: ask `findBehavior<T>(entity)`, `findInScene<T>()` or `forEachBehavior<T>(...)`. `findActiveCamera(scene())` is `camera()`.
  - `spawn()` with no name is gone; `spawn(name)` and `spawn(name, parent)` stay. `Prefab::instantiate` and `net().spawn` are `instantiate` and `instantiateShared`, which take a `PrefabRef`. `instantiate` takes a parent as well, and `at` is then its place under it.
  - `subscribe<Event>(...)` is `subscribe(...)`: the event is the one the function takes. `UIClickEvent` and `UIValueEvent` name the control by its `entity`, and `onClick(button, ...)` and `onChange(control, ...)` hear one.
  - `raycast` and `spherecast` return the hit, or nothing, where they filled one in.
  - The clock's calls lost their `get`: `getDeltaTime()` is `deltaTime()`, and so on. `getFixedAlpha()` is `secondsPastTick()`, in seconds where it was a share of a tick. `getFrameRate()` and `getFrameTime()` are gone: a `UIStats` shows both.
  - `input().actions()` is `project().actions`. `ProjectPaths` is `Roots` (`io/project/roots.h`), and `playerFile(name)` names a file in the player's folder.
  - `AnimationSystem::applyAnimation(a, t)` is `poseAt(a, a.time, t)`. `crossFadeTo` takes `AnimationEnd::Loop` or `AnimationEnd::Hold` in place of whether to loop. Asking again for a clip that has run out no longer plays it again: set the `Animator`'s `playing` for that.
  - `ReflectJson::fromJson(json, value)` takes the file it read, for its warnings: `fromJson(json, value, path.string())`. For a file of your own, `readOwnFile<T>` does it all.
- **Breaking, a networked game**:
  - Give the server and every player the new build together: `NET_PROTOCOL` is 20, where it was `NET_PROTOCOL_VERSION` 12, so a 1.0.15 build and a 2.0.0 one cannot play together. From then on raise the project's `version` with every build that you give to players, as two copies with different ones refuse each other.
  - `net().host(port, players, rate)` is `net().host()`, on the project's `netPort`. It starts the game's own server beside the game and joins it, where it made the game itself the server.
  - `net().connect(address, rate)` is `net().connect(address)`: the address as typed, on the project's `netPort` when it names no port.
  - `NetSchema::get().replicate<T>(name)` is `NetSchema::replicate<T>()`. The type needs a reflect block, with `VKM_ENUM_NAMES` for an enum that it holds, and then no `netEncode` and `netDecode` of its own. `netKeep` is `netCopyExact`.
  - A codec takes a `Network::BitWriter&` and a `Network::BitReader&` (`vkm_network/bit_stream.h`), whose calls are `writeU32`, `readU32` and so on, where they were `u32`, `u8` and `bits`. `Quantize::toSigned` and `Quantize::fromSigned` are in `Network` (`vkm_network/quantize.h`). `Quantize::writeVelocity` and `readVelocity` write and read a whole `glm::vec3`, where they took one number.
  - `net().replaying()` is `isReplaying()`, `net().simulates(scene(), entity)` is `isSimulated(entity)`, `net().isMine(entity)` is `isMine(entity)`, `net().commandFor(entity)` is `command(entity)`, and `NetSession::Rewind(...)` is `net().rewind(shooter)`. `ending()` says why a session ended or a join was refused, where `lastError()` did.
  - `net().sendMessage(bytes, size)` is `net().send(message)` with a reflected struct, and what read a `PlayerMessageEvent`'s bytes calls its `as<T>()`. The event is in `net/net_events.h`.
  - What a behavior makes with `spawn` on a server is no longer sent to the clients. Make what they should see with `instantiateShared`, or with `scene().createEntity()` for one that only holds replicated components.
  - Played alone, the game runs the callback of `onSpawn` too, so take out what made the offline player. `isMine()` and `command()` then answer for the character the callback returned, where they did for every entity: ask them on that one. A message sent offline reaches its handler, so apply it there alone.
  - `net().entityFor(scene, slot)` is gone: a replicated component holds an `EntityId`, which arrives as this end's own entity, where it held the server's slot.
  - `net().worldTime(clock())` is `worldTime()`. Keep one in a `double`.
  - A body put elsewhere by its `Transform` slides across the other players' screens: call `teleport`.
  - The server alone plays an `Animation` on what it sends. At a client its `playing` and `time` stand still, so start and stop it where `isAuthority()` is true. And `isSimulated()` is true at a client for all that the server never sends too: a static body, a fixed mesh, a part of a prefab that is placed in a scene.
  - A server asks the system for room for every seat's commands of the longest frame, so on Linux a server for many players needs `net.core.rmem_max` raised (`docs/net/using.md`).
- **Breaking, the rest of the code**:
  - **Entities**: `Scene::destroyEntity` destroys everything below the entity too, where its children moved up and stayed where they stood. To keep one, take it out with `HierarchyOperations::removeFromParent` first (`docs/ecs/hierarchy.md` says how it keeps its place). `destroyHierarchy` is gone, as `destroyEntity` does the same. A `Hierarchy`'s `parent`, `firstChild` and `nextSibling` are calls, such as `parent()`. The test given to `findLowestSlot` takes the `EntityId` first, as the function given to `forEach` does.
  - **Math**: `Easing`, `easingFunction` and `damp` are in `Math` (`base/math/easing.h`, `base/math/damp.h`). `Math::WORLD_AXIS_X` is `Math::WORLD_RIGHT`, `Math::WORLD_AXIS_Y` is `Math::WORLD_UP`, and `Math::WORLD_AXIS_Z` is `-Math::WORLD_FORWARD`. `Math::rayThroughNdc` takes the inverse view and the inverse projection, where it took their product. `Camera::computeProjection` takes the player's field of view last, `playerSettings().fieldOfView` or `std::nullopt`. `Math::Random::boolean()` is `Math::Random::rng().nextBool()`.
  - **glm**: a vector names its parts `x`, `y`, `z` and `w` alone, so `color.a` is `color.w`.
  - **Loading**: `loadCookedMesh`, `loadCookedTexture` and their siblings are `loadAsset<MeshAsset>(name, resources())` (`io/asset/asset_loader.h`). `AssetLibrary` is `AssetFolder::project()` (`io/asset/asset_folder.h`).
  - **Meshes**: `generateCube`, `generateSphere`, `generateCylinder`, `generateDefaultMaterial` and the other generators are gone: load a mesh from a file, or fill a `MeshAsset` by hand. Its `boundsMin` and `boundsMax` are its `bounds`, which `computeAndSetBounds()` sets.
  - **Textures**: `TextureInternalFormat` alone says a texture's pixels (`resource/asset/texture_params.h`). `TexturePixelFormat` and `TexturePixelType` are gone.
  - **Fields that name an asset**, such as a `Mesh`'s `mesh`, an `AudioSource`'s `clip`, a material's maps and a terrain's `layers`, are `AssetRef`s. A handle goes in and comes out as before, but beside one in a `?:` write `TextureHandle(material.albedoTexture)`.
  - **Plants**: a terrain's `perSquareMeter` is spelled with `er` at its end too.
  - **Sounds and rigs**: an `AudioClipAsset` is made by `Audio::Clip::make`, and `ClipSamples` is gone. Its `sampleRate` and `channels` are calls. A `SkeletonAsset`'s `bindPose` holds a `BonePose` a bone, where it held a `Transform`.
  - **Text**: `measureText` takes the text's `capitals` last, and `uiFont(resources(), text.font)` finds the font that a `UIText` is drawn in (`system/ui/ui_fonts.h`).
  - **Colliders and ragdolls**: `addMeshCollider` takes the `ResourceManager` first. A `RagdollSettings` has no `minBoneLength`, `stiffness` or `boneLayer` any more.
  - **A component as JSON**: `ComponentSerializer::save(value)` of one that names no asset and no entity is `ReflectJson::toJson(value)`, and `load(json, value)` is `ReflectJson::loadFields(json, value, ReflectJson::PlainData{})`. A file that got `<nlohmann/json.hpp>` or the scene's settings through `component_serializer.h` includes them itself.
  - **Types that moved to a library**, in `Vkm` and not `Vkm::Engine`: `RigidbodyMotion` is `Physics::Motion`, `JointType` is `Physics::JointType`, `AudioRolloff` is `Audio::Rolloff`, `VoiceParams` is `Audio::VoiceParams`, `NetAddress` is `Network::Address`, and `WindowMode` and `CursorMode` are in `Platform`. vkmGL is vkmOpenGL.
  - **The thread pool**: `parallelFor` and `ThreadPool::Batch` are in `Platform`, and `ThreadPool::get().addBatch`, `waitForBatch` and `addTask` are functions there (`vkm_platform/threading/thread_pool.h`). A batch that nobody has waited for waits as it is destroyed, so declare it after all that its work uses. A loop's body that creates or destroys an entity, adds or removes a component or sends an event asserts now: collect what to do, and do it after the loop.
  - **The log**: a module's build names its log category, `"GAME"`, so take out a file's own `#define VKM_LOG_CATEGORY`. `LogLevel::FATAL` and its siblings are `Vkm::Log::Level::Fatal` and so on. `LOG`, `LOG_TRACE`, `LOG_VERBOSE` and the `_C` forms but those of Info, Warning and Error are gone. A `LOG_*` whose arguments do not fit its format warns.
- **Breaking, headers**: they moved, by subject.
  - `system/script/behavior_api.h` brings `Behavior<T>`, `addBehavior`, `VKM_GAME_MODULE`, glm and the log, and nothing else. Include each component, and whatever else a file uses, by its path.
  - `logger.h` is `vkm_log/logger.h`, and `l_assert.h` is `vkm_log/assert.h`.
  - `core/math/`, `core/event/`, `core/fnv1a.h`, `core/utf8.h` and `debug/profiler.h` are in `base/`, and `core/reflect.h` is `base/reflect/reflect.h`, with `VKM_ENUM_NAMES` in `enum_names.h` beside it. `core/math/bounds.h` is `base/math/aabb.h` and `base/math/ray.h`. `core/event/bus.h` is gone.
  - `core/engine_config.h` is gone. `system/render/render_limits.h`, `io/project/tick_rate.h` and `io/project/project.h` hold its limits.
  - `ecs/component/core/` is `ecs/component/scene/`, but `net_local.h` and `net_spawn.h` are in `ecs/component/net/`, and `missing_assets.h` is gone. `script_component.h` is in `ecs/component/script/`.
  - From `ecs/component/render/`, lights, probes and volumes went to `ecs/component/light/`, decals and particles to `ecs/component/effect/`, and `terrain.h` to `ecs/component/landscape/`.
  - `ecs/environment.h` and `ecs/physics_settings.h` are in `ecs/settings/`.
  - `io/project.h` and `system/render/render_settings.h` are in `io/project/`. `io/reflect_json.h` and `io/json_file.h` are in `io/json/`.
  - `ecs/component/animation/animation_track.h` is part of `animation.h` beside it, and `system/physics/authoring/mesh_collider.h` of `collider_fit.h`.
  - `platform/input/input_map.h` is `core/input_map.h`, and the rest of `platform/input/` is in `input/`. A game includes no GLFW header: `glfw_include.h` and `input_handle.h` are gone.
  - `system/ui/`'s events, screen view and draw data are in `core/frame/`. `system/physics/query/query.h` is `system/physics/query.h`. `debug/engine_error_log.h` is in `debug/error/`.
  - `net/prediction/` is `net/latency/`, and `net/wire/bit_stream.h` is `vkm_network/bit_stream.h`.
  - `system/script/reflected_behavior.h` is `system/script/behavior.h`, and `module_entry.h` is in `system/script/module/`.
- **Breaking, tools**:
  - `vkm build` lost `--compiler`, `--generator` and what followed `--`, and `vkm package` lost `--out`, `--name`, `--server` and `--debug-info`. A script that passes one stops, with `unrecognized arguments` or, for what followed `--`, `does not exist`. Take `--server` out: a game with `vkmSetupNetwork` always gets its server. A package holds `licenses/` where it held `LICENSE-vkmEngine.txt`. The symbols always lie beside the package.
  - The SDK no longer exports `vkmEngine::vkm_warnings`, so a game's `CMakeLists.txt` that links it drops it. `vkm_add_gameplay_module` adds the precompiled header and the log category itself.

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

## 1.0.0

The first official release of vkmEngine.
