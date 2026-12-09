# Rendering in a game

How to set the way a game looks and what its picture costs: the settings and the player's choices, color grading, cameras, outlines, decals, fog, a first-person weapon and debug drawing. Read the section you need.

Four things decide how a game looks, and each has its place:

- **The project's settings**, `RenderSettings`, hold the look and the cost of every frame.
- **The scene's `Environment`** holds the sky, the night and the fog.
- **The lights** and their shadows are entities. See [Lighting a scene](lighting.md).
- **The materials** are assets. [Water](../water.md) and [particles](../particle.md) have pages of their own.

The edges of shapes are smoothed by multisampling (`msaaSamples`). There is no temporal antialiasing, no FXAA, no motion blur and no lens flare.

## Render settings

`RenderSettings` (`src/engine/io/project/render_settings.h`) is the `render` block of `project.json`. The editor's Render Settings window edits it, and [the list of settings](../reference/settings.md) has every field.

**A game changes them through `Graphics`** (`src/engine/core/graphics.h`), which a behavior gets with `graphics()`:

- `settings()` is what the frame is drawn with.
- `set()` changes it from the next frame on.
- `setQuality()` applies one of the `GraphicsPreset` tiers.

Four effects are the project's to allow: ambient occlusion, reflections, bloom and soft shadows. One that the project has off stays off, whatever the game or the player asks.

**A value that the renderer does not support,** such as 3 samples, is replaced (`RenderSettings::revertUnrenderable`). What you get depends on where the value comes from:

| From | What is kept | How you hear of it |
|---|---|---|
| `project.json` | The engine's default | A warning in the log |
| A player's file | The project's value | A warning in the log |
| The game's code | What was drawn with | An assert, and a warning |

**The player's choices** are kept in their own folder, in `graphics.json`, and read again at the next start. They are what a tier sets, the occlusion culling, and the window: its mode, vsync and a frame cap (`setWindowMode`, `setVSync`, `setFrameCap`). A game opens fullscreen with vsync until its player chooses otherwise. When `vkm` starts it, it opens in a window (`vkm_runtime --windowed`).

**Debug views** (`RenderMode`) show one part of the picture, such as the lighting alone or the normals. The editor has them in its view, and a run shows one with `vkm_runtime --view "Lighting Only"`, by the name that the editor lists.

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

A strip must be read texel by texel, without compression. The editor writes that into its `.import` file when you pick it (`"filter": "nearest"`, `"mips": false`). A strip of another shape is reported once in the log, and the frame is drawn without a grade.

A game changes the grade from code, with the `gradingLut` of the settings that it gives to `graphics().set()`.

## Cameras

**Which camera.** A frame is drawn through the scene's active camera. While the one that the engine chose is active, it stays, even when another becomes active. So to change cameras, turn off the old one's `active`. Then the active camera with the lowest slot is taken, which is most often the one that was made first.

A behavior's `camera()` and `screen()` use the same camera, and so does the ear when no listener is in the scene. When no camera is active, only the game's UI is drawn, and the log says so once.

**Where it stands.** A camera stands where its entity is in the world. So a camera that is a child of a vehicle rides along.

**A camera that follows a character** needs no code. Give it a `FollowCamera` (`src/engine/ecs/component/render/follow_camera.h`) and set its `target`. The camera must not have a parent, because `FollowCameraSystem` writes its `Transform` as a place in the world, in every frame in which the world moves:

- **It stands** `distance` behind a point that is `height` above the target.
- **It turns** with the pointer, while the action named by `lookAction` is held, or while the cursor is disabled. `minPitch` and `maxPitch` limit how far up and down it looks.
- **Its rotation is the direction of view.** So it starts as you placed it, and a game turns it by writing the rotation.
- **A wall pulls it in.** When something static or kinematic stands between the point and the camera, the camera moves in front of it at once, so no frame looks through a wall. It moves back out slowly. A dynamic body, such as a crate or a player, never pulls it in.
- **It does not lag.** It reads the target where this frame draws it, and the pointer as it moved in this frame.

In a network game, each player's computer points the camera at its own character. Once `isMine()` is true: `scene().get<FollowCamera>(camera()).target = entity();`.

## What a mesh promises

`Mesh` (`src/engine/ecs/component/render/mesh.h`) names the mesh and the material. It also says whether the mesh casts shadows (`castShadows`), who sees it (`seenBy`) and whether it may move (`movable`). To hide one, use [`Hidden`](../ecs/hierarchy.md#hiding).

**Fixed meshes.** Turn `movable` off for scenery. It promises that the mesh never moves, changes or hides while the world runs. The engine then works it out once and keeps the result, and [baked light](lighting.md#baked-shadows) can fall on it.

- When a mesh breaks its promise, the engine finds it after some frames. The log says so once, and everything is worked out again.
- A skinned mesh, water with waves and a viewmodel are never kept, whatever they promise.
- While you edit in the editor, nothing is kept, so you can move a fixed mesh there.

**Level of detail.** An `LOD` component (`src/engine/ecs/component/render/lod.h`) draws coarser meshes farther away. [Importing](../pipeline/importing.md#levels-of-detail) says how to make them. A level's `fromDistance` is meant for a vertical field of view of 60 degrees, and is scaled for any other. One level fades into the next, and a mesh that is too small to see fades out, so nothing pops.

**Occlusion culling** (`RenderSettings::occlusionCulling`, off by default) skips what is hidden behind other things. Hidden pixels are never shaded anyway, so it saves the work on vertices alone, and helps only where the graphics card limits the frame and much is hidden. The picture is the same either way, but where two surfaces lie at the same depth, the other one may show.

## Outlines

An `Outline` (`src/engine/ecs/component/render/outline.h`) draws a line of one color around the mesh on its entity, so the mesh stands out.

- `width` is in pixels of the window, at any distance.
- `color` is linear. Neither light nor exposure changes it, so it looks the same in a dark scene and in a bright one.
- `throughWalls` also shows the line where something stands in front.

## Decals

A `Decal` (`src/engine/ecs/component/effect/decal.h`) puts a picture on the surfaces around it: a bullet hole, a scorch mark, a player's paint. It projects the albedo of its material along the entity's forward direction. It covers what lies in its box, which is a cube one meter wide, scaled by the `Transform`. It fades on a surface that turns away from it.

Its `color` multiplies the material, so one material serves every color. It is lit as the surface under it is, but no [baked shadow](lighting.md#baked-shadows) falls on it.

## Fog

The scene's fog (`Environment::fog`, `FogSettings`) is lit by every light, and each light's shadow falls through it. So you see shafts of light.

- **Height.** It is densest at `height` and below. Above that it thins, the faster the larger `heightFalloff` is.
- **Direction.** `anisotropy` says how much light it scatters forward. With a high value, you see a bright glow when you look toward a light.
- **Distance.** It is worked out as far as `maxDistance` from the eye. A point farther away takes the fog up to there. Keep it no larger than the sun's `shadowDistance`: past its shadows, the sun would light the fog where it should be dark.

## The viewmodel

The arms and the weapon of a first-person game are meshes with `Mesh::seenBy` set to `Viewmodel`. Only the eye sees them, and it draws them in their own way:

- They have a field of view of their own, the camera's `viewmodelFovY`. So they keep their look when the player changes the field of view of the game. At 0, they use the camera's `fovY`.
- A weapon held close is not cut off, and one pushed into a wall stays in front of it.

They are lit and shadowed where they are. They cast no shadow themselves, no probe records them, and no decal lands on them.

The body of the same character is the other way round. With `AllButEye` it casts its shadow, and its own eye does not see it.

A `ParticleEmitter` with `seenBy` set to `Viewmodel` is drawn the same way, so a muzzle flash stays at the barrel. With an orthographic camera, none of this applies.

## Debug drawing

`DebugDraw` (`src/engine/debug/draw/debug_draw.h`) draws lines and shapes in the world, for a frame or longer. A behavior reaches it with `debugDraw()`, and a system with `ctx.debug`.

`debugDraw().sphere(center, radius, color)` is a whole call. A `DebugStyle` adds a width, a time that it stays, a depth mode and a category. The header says how long a drawing stands, and which threads may draw. A game that you [ship](../tools/building.md#the-shipping-engine) draws none of it.

**Categories** (`DebugCategory`) are shown and hidden by the program, with `setShown`. `General` is for your own drawings and is on from the start. The others are the engine's: shapes for components, the rays of the acoustics, the contacts of the last tick, the frame rate. The editor has them under View > Show. A game without the editor turns on what it wants.

## Headers

- `src/engine/io/project/render_settings.h` - `RenderSettings`
- `src/engine/core/graphics.h` - `Graphics`, `GraphicsPreset`
- `src/engine/core/render_mode.h` - `RenderMode`
- `src/engine/ecs/settings/environment.h` - `Environment`
- `src/engine/ecs/component/render/` - `Mesh`, `LOD`, `Outline`, `Camera`, `FollowCamera`
- `src/engine/ecs/component/effect/decal.h` - `Decal`
- `src/engine/debug/draw/debug_draw.h` - `DebugDraw`; `debug_category.h` has its categories
