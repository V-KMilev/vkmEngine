# Rendering in a game

How to set the way a game looks and what its picture costs: the settings and the player's choices, color grading, cameras, meshes and their colors, outlines, decals, fog, a first-person weapon and debug drawing. Read the section you need.

Four things decide how a game looks, and each has its place:

- **The project's settings**, `RenderSettings`, hold the look and the cost of every frame.
- **The scene's `Environment`** holds the sky, the night and the fog.
- **The lights** and their shadows are entities. See [Lighting a scene](lighting.md).
- **The materials** are assets. [Water](../water.md) and [particles](../particle.md) have pages of their own.

The edges of shapes are smoothed by multisampling (`msaaSamples`). There is no temporal antialiasing, no FXAA, no motion blur and no lens flare.

## Render settings

`RenderSettings` (`src/engine/io/project/render_settings.h`) is the `render` block of `project.json`. The editor's Render Settings window edits it, and [the list of settings](../reference/settings.md) has every field.

**A game changes them through `Graphics`** (`src/engine/core/graphics.h`), which a behavior gets with `graphics()`:

- `settings()` is the game's look: the project's settings, with what the game changed.
- `set()` changes it from the next frame on, such as the exposure in a dream.
- What the player chose goes over it as the frame is drawn, so a game never takes a choice away: a tier (`GraphicsPreset`) and options of their own (`GraphicsChoices`, in [the player's settings](../ui/using.md#settings)).

Four effects are the project's to allow: ambient occlusion, reflections, bloom and soft shadows. One that the project has off stays off, whatever the game or the player asks.

**A value that the renderer does not support,** such as 3 samples, is replaced (`RenderSettings::revertUnrenderable`). What you get depends on where the value comes from:

| From | What is kept | How you hear of it |
|---|---|---|
| `project.json` | The engine's default | A warning in the log |
| A player's choice, from their file or a game | The game's value | A warning in the log |
| The game's code | What it was before | An assert, and a warning |

**The window is the player's too** (`WindowChoices`): its mode, vsync and a frame cap. Until its player chooses otherwise, a packaged game opens fullscreen and one you are making opens in a window, both with vsync. Fullscreen and borderless both fill the monitor. A fullscreen game is minimized when the player goes to another window, and rests then, at one frame for each refresh of the display. A borderless one stays on its monitor and draws on, as a game in a window does, and the other window can lie over it. The players of `vkm run --players` always get a window each (`vkm_runtime --windowed`).

**Debug views** (`RenderMode`) show one part of the picture, such as the lighting alone or the normals. The editor has them in its view, and a run shows one with `vkm_runtime --view "Lighting Only"`, by the name that the editor lists.

**A screenshot.** `graphics().saveScreenshot("shot.png")` writes the next frame that the game draws, its UI too, and the game does not wait for the file. With a name in `.rgb` it writes the bare rows of pixels into a folder that exists, for a film that another program reads from a pipe. A film that asks for frames faster than they are written slows the game to that pace, and loses none. For a game that is played alone, `onRealtimeUpdate` can make each picture one tick after the last, however long it takes: once `isCovered()` is false, pause with `clock().setPaused(true)`, and ask for one `clock().requestStep()` and one picture in every frame.

**Exposure** is in stops: one more stop doubles the light. The frame is multiplied by 2^`exposure` before the tonemap, so 0 shows it as it is lit. The default is 1, which suits the daylight of the procedural sky.

**Bloom** follows the frame as it is shown: what glows is what is brighter than a sunlit white after the exposure, at any exposure. The glow is as strong at any size, and spreads over the same share of the screen within a factor of two.

With `autoExposure`, the engine adapts to the brightness of the frame, as an eye does, and adds `exposure` to the result. `exposureMinimum` says how far it may darken a bright frame, and `exposureMaximum` how far it may brighten a dark one.

**Render scale.** `renderScale` draws the scene at a share of the window's size. Below 1, the frame is enlarged by a filter that follows edges, and then sharpened. The UI is drawn after that, at full size, so it stays sharp.

**`textureAnisotropy`** keeps the ground sharp in the distance. 1 is off, and the driver sets the highest value. A normal map or a data map takes at most 4x, because the difference shows less there than in a color.

## Color grading

A grade changes the colors of the finished frame, for a mood or a season. It is a lookup table, which the engine reads from an image of the project, called a strip. `gradingLut` names the strip, and `gradingStrength` says how much of the grade to mix in. Without a strip, or at a strength of 0, the step is skipped.

You make a grade in any image editor:

1. In Render Settings, press **Bring In Neutral**. It copies the engine's neutral strip into the project as `assets/grading/neutral.png` and uses it. The neutral strip changes nothing.
2. Take a screenshot of the game.
3. Grade the screenshot with color adjustments only: curves, levels, hue and saturation, color balance, a gradient map. Then do the same to the strip. Anything that moves or blurs pixels breaks the table.
4. Save the strip under its own name, as a PNG, without converting its colors. Then **Pick** it.

**What a strip is.** It is N squares side by side, each N by N texels, so 32 squares are 1024 by 32 (`RenderSettings::gradingLutSize`). In a square, red rises to the right and green rises upward, and blue rises from square to square. The values are those that the screen shows.

A strip is read as a table: every texel as it is, with a byte for each color. That comes from its use, so what its `.import` file says does not matter. The editor refuses an image of another shape. When a game names such an image, the log says so once, and the frame is drawn without a grade.

A game changes the grade from code, with the `gradingLut` of the settings that it gives to `graphics().set()`.

## Cameras

**Which camera.** A frame is drawn through the scene's active camera. A behavior looks through another with `setCamera(other)`, which turns that one's `active` on and every other camera's off. Where several are active, the one that the engine chose stays while it is active. After it the one with the lowest slot is taken, which is most often the one that was made first.

A behavior's `camera()` and `screen()` use the same camera, and so does the ear when no listener is in the scene. When no camera is active, only the game's UI is drawn, and the log says so once.

**Where it stands.** A camera stands where its entity is in the world. So a camera that is a child of a vehicle rides along.

**Its field of view.** A perspective camera draws at its `fovY`. With `takesPlayerFov` on, it draws at the field of view the player chose instead, once they chose one ([Settings](../ui/using.md#settings)). It is off unless set, so a cutscene's shot keeps its framing whatever the player chose. The cameras the engine makes for a player have it on: the editor's new camera and a new project's. `zoom` narrows whichever it draws at, such as 0.75 while aiming. It is not saved.

**A camera that follows a character** needs no code. Give it a `FollowCamera` (`src/engine/ecs/component/render/follow_camera.h`) and set its `target`. The camera must not have a parent, because `FollowCameraSystem` writes its `Transform` as a place in the world, in every frame in which the world moves:

- **It stands** `distance` behind a point that is `height` above the target. With both at 0 and the character's eyes as the target, it is a first-person view. A `CharacterEye` on the eyes lowers it smoothly as the character crouches ([the character controller](../physics/using.md#the-character-controller)).
- **It turns** with the pointer, while the action named by `lookAction` is held, or while the cursor is disabled. `minPitch` and `maxPitch` limit how far up and down it looks.
- **Its rotation is the direction of view.** A game turns it by writing the rotation.
- **It starts out looking the way the body was put.** When `teleport` or [`instantiateShared`](../net/using.md#spawning) put the body that carries the target, the camera turns to face as the body did then. So a new player looks the way their start faces. Any other camera starts as you placed it. One that you give another body while it follows one, as on the way into a vehicle, keeps its look, unless the one it followed was destroyed, as when a player comes back as a new character. The driver of a vehicle that was destroyed keeps the look too, unless your code put that driver somewhere since.
- **A wall pulls it in.** When the camera's own way meets something static or kinematic, the camera moves in front of it at once, so no frame looks through a wall. Something that only stands between the point and the camera, such as a lamp post going by, pulls it in only after `FollowCameraSystem::HOLD_TIME`, so a passing post does not yank the view. It moves back out from rest and settles without a jolt. A dynamic body, such as a crate or a player, never pulls it in.
- **Pushed onto the character, it does not show it.** With a wall close behind the player, the camera ends up nearer to the character than that is wide, and would see its inside. The character's meshes that are seen by `All` are then left out of the picture, and their shadows stay.
- **A teleport cuts it.** When the body that carries the target is put somewhere else by `teleport`, the camera is behind it in that frame and looks the way the body was put to face ([Teleporting](../physics/using.md#teleporting)).
- **It can glide in.** With `glide` above zero, a camera that starts following, at Play or when it gets a target, moves from where it stands to its place over that many seconds, so a game can blend from a menu's view. Meanwhile it looks the way its rotation says. A glide whose next step would pass into something static or kinematic cuts to its place instead, as does one that starts inside something, so no frame looks through a wall. At 0 it cuts.
- **It does not lag.** It reads the target where this frame draws it, and the pointer as it moved in this frame.
- **It glides over what the feet meet.** Carried by a [character](../physics/using.md#the-character-controller), it eases over an edge, a step and a landing, which move the body at once.
- **It turns as the player chose.** It turns at the player's mouse sensitivity, upside down if the player inverts the look ([Settings](../ui/using.md#settings)), and slower as the camera's `zoom` narrows the view.

In a network game, each player's computer points the camera at its own character, in `onUpdate` once `isMine()` is true: `get<FollowCamera>(camera()).target = entity();`.

## One material, many colors

`Mesh::color` multiplies the color of the material, so one gray car material gives a red car and a blue one. It is white until you set it, with **Color** on the Mesh card or from code:

```cpp
// Red when it is hit: m_hurt goes from 1 back to 0.
get<Mesh>().color = glm::mix(glm::vec3(1.0f), glm::vec3(1.0f, 0.1f, 0.1f), m_hurt);
```

- **It may change in every frame.** Things of one mesh and one material are drawn together, whatever their colors, and no shadow and no baked light is made again.
- **Above 1 it brightens,** as for a white flash. Nothing glows from it: emission, sheen and the clear coat keep the material's own colors. Paint that a [decal](#decals) lays on it keeps its color too.
- **A mesh with `movable` off keeps its color** while the world runs, as the light that it throws on what is near is baked.

## What a mesh promises

`Mesh` (`src/engine/ecs/component/render/mesh.h`) names the mesh, the material and its [color](#one-material-many-colors). It also says whether the mesh casts shadows (`castShadows`), who sees it (`seenBy`) and whether it may move (`movable`). To hide one, use [`Hidden`](../ecs/hierarchy.md#hiding).

**Fixed meshes.** Turn `movable` off for scenery. It promises that the mesh never moves, changes or hides while the world runs. The engine then works it out once and keeps the result, and [baked light](lighting.md#baked-shadows) can fall on it. Probes and volumes show it, as they leave out what may move.

- Each time a mesh breaks its promise, the level's baked light is made again. The log names the first mesh that does, once a world: turn `movable` on for it. In the editor, Play names it only while the editor is hidden (**F5**). One that moved is found only after some frames.
- A skinned mesh, water with waves and a viewmodel are never kept, whatever they promise.
- While you edit in the editor, nothing is kept, so you can move a fixed mesh there.

**Level of detail.** A mesh that has [coarser levels](../pipeline/importing.md#levels-of-detail) is drawn with them farther away, wherever it is used. A narrow field of view and a larger scale keep its detail farther. One level fades into the next, and a mesh that is too small to see fades out, so nothing pops. A mesh that your code makes gets its levels from the code: put them into its `levels`, near to far, and give each a `drawnFrom` (`src/engine/resource/asset/mesh_asset.h`).

**Occlusion culling** (`RenderSettings::occlusionCulling`, off by default) skips what is hidden behind other things. Hidden pixels are never shaded anyway, so it saves the work on vertices alone, and helps only where the graphics card limits the frame and much is hidden. The picture is the same either way, but where two surfaces lie at the same depth, the other one may show.

## Outlines

An `Outline` (`src/engine/ecs/component/render/outline.h`) draws a line of one color around the mesh on its entity, so the mesh stands out.

- `width` is in pixels of the window, at any distance.
- `color` is linear. Neither light nor exposure changes it, so it looks the same in a dark scene and in a bright one.
- `throughWalls` also shows the line where something stands in front.

## Decals

A `Decal` (`src/engine/ecs/component/effect/decal.h`) lays a material on the surfaces in its box: a splat of paint, a scorch mark, a dent. Its box is a cube one meter wide, scaled by the `Transform`; a box scaled to 0 along an axis lays nothing. It projects along the entity's forward direction. It fades on a surface that turns away from it, and toward either end of the box's depth.

It lays its material's color, surface and normal map on the surface before the surface is lit, so it is lit and shadowed as that surface is, by baked shadows too:

- **Color.** The material's albedo, and its albedo map's alpha as the decal's shape. The material's opacity is the share of its color that covers: at 0 the surface keeps its own color, as under a dent or a wet mark.
- **Surface.** Its roughness, metallic and occlusion, and its normal map, over the whole shape. So wet paint shines on a dry wall, and a dent catches the light. Its occlusion multiplies the surface's. Without a normal map it keeps the surface's own bumps, as thin paint does; with one, its shape takes their place, as strong as on a mesh of that material (`normalScale`).

A decal reads its material's albedo map, its normal map, and its combined roughness and metallic map, the engine's or glTF's. It reads no occlusion map and no separate roughness or metallic map: their values stand alone. It lays no emission, clear coat, sheen, subsurface or transmission, so a decal does not glow.

The materials that decals lay share the room for their maps. All their albedo maps are drawn at one size, the largest one's, halved until they fit together, and so are their normal and surface maps. With 2K maps, two materials are drawn whole, up to eight at 1024 texels a side, and up to 32 at 512. No square map is drawn at more than 2K. The log says so once when maps are drawn smaller than they are.

Its `color` multiplies the material's, so one material serves every color. `strength` fades the whole decal, color and surface alike.

It lands on what you can see through too. Paint on glass covers the glass as far as the paint's opacity goes, and lets that much less light through. The alpha of the surface's albedo map says where there is something to paint, so the holes of a net stay open: give glass its opacity in the material, not in the map. Opaque surfaces take their decals from one draw of all the boxes, and see-through and alpha-masked ones lay theirs as they are drawn; a decal looks the same on either ([Inside the renderer](inside.md#decals)). On opaque surfaces a decal costs the pixels its box covers, so many small splats cost little more than a few; on the others, a pixel tries the decals whose boxes reach near it. On the frame thread a decal costs a look each frame to see whether it changed, and only one that moved or changed is written again.

`landsOn` says what it lands on, by whether it moves:

- `Scenery`, by default: meshes with `movable` off, and the terrain with its plants. A player who stands in a splat's box is not painted.
- `Movable`: meshes that may move. Paint on a player, which goes where the player goes as a child of the player's entity.
- `All`: both.

A mark that `instantiateOn` puts on a body that moves lands on `Movable` where its prefab says `Scenery` ([Make a prefab appear](../recipes/moving-and-acting.md#make-a-prefab-appear)).

A later decal lies over an earlier one, in the order they were added, whatever is removed. No decal lands on the viewmodel, water or particles, and no bake records one. A frame lays at most `Config::MAX_DECALS` decals; past that, it lays the newest and leaves out the oldest, and says so once.

## Fog

The scene's fog (`Environment::fog`, `FogSettings`) is lit by every light, and each light's shadow falls through it. So you see shafts of light.

- **Height.** It is densest at `height` and below. Above that it thins, the faster the larger `heightFalloff` is.
- **Direction.** `anisotropy` says how much light it scatters forward. With a high value, you see a bright glow when you look toward a light.
- **Distance.** It is worked out as far as `maxDistance` from the eye. A point farther away takes the fog up to there. Outdoors, let it reach as far as the haze should. In a hall or a canyon, keep it within the sun's `shadowDistance`: past its shadows, the sun lights the fog where it should be dark.

## The viewmodel

The arms and the weapon of a first-person game are meshes with `Mesh::seenBy` set to `Viewmodel`. Only the eye sees them, and it draws them in their own way:

- They have a field of view of their own, the camera's `viewmodelFovY`. So they keep their look when the player changes the field of view of the game. At 0, they draw at the camera's (`Camera::fieldOfView`), which is the player's choice where the camera takes it.
- A weapon held close is not cut off, and one pushed into a wall stays in front of it.

They are lit and shadowed where they are, and they shade one another: ambient occlusion darkens the places where they meet, and under the sun one with `castShadows` on casts its shadow on the others. None of this falls on the world, and under a lamp or a spot they cast no shadow at all. No probe records them, and no decal lands on them.

The body of the same character is the other way round. With `AllButEye` it casts its shadow on the world, and its own eye does not see it. Under the sun it casts none on the viewmodel's meshes, which it would cover with the shadow of arms that the player cannot see. Under a lamp or a spot it does.

A `ParticleEmitter` with `seenBy` set to `Viewmodel` is drawn the same way, so a muzzle flash stays at the barrel. With an orthographic camera neither has a view of its own, so a wall can cover them.

## Debug drawing

`DebugDraw` (`src/engine/debug/draw/debug_draw.h`) draws lines and shapes in the world, for a frame or longer. A behavior reaches it with `debugDraw()`, and a system with `ctx.debug`.

`debugDraw().sphere(center, radius, color)` is a whole call. A `DebugStyle` adds a width, a time that it stays, a depth mode and a category. The header says how long a drawing stands, and which threads may draw. A game that you [ship](../tools/building.md#the-shipping-engine) draws none of it.

**Categories** (`DebugCategory`) are shown and hidden by the program, with `setShown`. `General` is for your own drawings and is on from the start. The others are the engine's: shapes for components, the rays of the acoustics, the contacts of the last tick, the frame rate. The editor shows all but the frame rate, and View > Show turns each of them off and on. A game without the editor turns on what it wants. A frame shows at most `DebugDraw::MAX_LINES` lines, and past that the engine's are left out before yours.

## Headers

- `src/engine/io/project/render_settings.h` - `RenderSettings`
- `src/engine/core/graphics.h` - `Graphics`, `GraphicsPreset`
- `src/engine/core/render_mode.h` - `RenderMode`
- `src/engine/ecs/settings/environment.h` - `Environment`
- `src/engine/ecs/component/render/` - `Mesh`, `Outline`, `Camera`, `FollowCamera`
- `src/engine/ecs/component/effect/decal.h` - `Decal`
- `src/engine/debug/draw/debug_draw.h` - `DebugDraw`; `debug_category.h` has its categories
