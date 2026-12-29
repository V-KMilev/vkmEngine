# Lighting a scene

How to light a level: the lights and their shadows, the sun and the sky, the light indoors, and baked shadows for what never moves. [The recipe](../recipes/light-a-scene.md) does it step by step. Read this page to know what each choice means.

Light in a scene comes from two places. **Direct light** comes straight from a `Light`: a sun, a lamp or a spot. **Ambient light** is all the rest, which has bounced around or comes from the sky.

## Lights

`Light` and its fields are in `src/engine/ecs/component/light/light.h`. A light stands where its entity's `Transform` is. A sun and a spot shine along the entity's forward direction, -Z.

- **`intensity`** is how bright it is. A sun shines alike everywhere. The light of a lamp or a spot falls off with the square of the distance, so one of 12 lights the floor 2 m below it as a sun of 3 does.
- **`radius`** is how far the light of a lamp or a spot reaches, in meters. It ends there, so a small one costs less.
- **`sourceRadius`** is the size of the light: the radius of a lamp or a spot in meters, or the angle of a sun's radius in radians. A larger light has a larger highlight and softer baked shadows, and a larger sun is drawn larger in the sky.
- **`flicker`** makes a lamp or a spot waver as a fire does, by the world's clock (`flickerWave`). It never changes `intensity`, so your code reads the steady value and the scene saves it. A sun does not flicker.
- **`shadows`** is `None`, `Live` or `Baked`. A live shadow is drawn as things move. `Baked` is for a light that never moves ([Baked shadows](#baked-shadows)). Something made of a `Transparent` material shades less the clearer it is, by its opacity and its `transmission`, so clear glass casts no shadow.
- **`inCaptures`** off leaves the light out of the probes and the volume ([Ambient light](#ambient-light)). Turn it off for a light that never holds still, such as a torch that a character carries. They are made again when a light in them changes, so near such a light they would never be done.
- **`shadowPriority`** decides which lamps and spots keep their shadow when there are more than fit. The highest win, and then the nearest. Today two lamps fit, and six spots, or two beside a sun. A spot too wide for one shadow map counts as a lamp. The others cast none, so they shine through walls, and the log says so once. A `Baked` one counts too, because what moves takes a live shadow from it: one that does not fit has its baked shadows alone.
- **`shadowDistance`** is how far from the camera a sun's shadows reach.

One sun is enough. When a scene has more than one directional light, the one with the lowest slot, most often the first one made, is the **key light** (`findKeyLight`), which the sky drives. Of those that cast, only the one with the lowest slot has a shadow.

## The sun and the sky

**The scene's `Environment` says where the sun is,** with `sky.sunElevation` and `sky.sunAzimuth`. So the sky works without any directional light.

**While the sky is procedural, it drives the key light.** `SkySystem` writes the light's rotation, color and intensity in every frame. By day they come from `sky.lightColor` and `sky.lightIntensity`, and by night from `night.moonlightColor` and `night.moonlightIntensity`. So set those in the environment. What you set on the light itself is overwritten in the next frame. Its shadow settings and its `sourceRadius` stay its own.

**The same sun lights the scene and the sky,** so a brighter sun gives a brighter sky. Two settings change only a part:

- `sky.intensity` says how bright the sky is, and with it the light that comes from it. Lamps and things that glow keep their light, in a room's reflections too.
- `sky.sunDiscIntensity` says how bright the drawn sun is, for each unit of `sky.lightIntensity`. The disc is as large as the key light's `sourceRadius`.

When the sun is below the horizon, the sky has a faint glow, a moon and stars.

**Clouds** come with the [weather](../weather/using.md#the-clouds). They dim the sun and lay moving shadows on the ground.

**An image can be the sky.** Turn `sky.procedural` off and name an image in `sky.hdrPath`, by its path from the project's root. It is read as an equirectangular image: the whole sky unrolled into one picture, twice as wide as high. It gives the picture behind the scene and the ambient light. The key light then stays as you set it.

## Ambient light

Two components record the light around them, and the surfaces in their box take it. A `ReflectionProbe` gives reflections, and an `IrradianceVolume` gives soft light.

**What a surface reflects** comes from a `ReflectionProbe` that covers the point. Where several cover it, the one with the smallest box comes first, so a room's probe wins over the yard's. Where none does, the sky is reflected.

The box of a probe (`halfExtents`) is also what its picture is projected onto. At the faces of its box a probe counts nothing. So let the box reach to the middle of the walls, the floor and the ceiling, and the reflections line up with them. Over `falloff`, a share of the box, the probe fades into what is around it: the larger probe whose box covers the point too, or else the sky. A new probe has none. Keep it at 0 in a closed room, or the sky shows along the walls.

**The soft light from all around** comes from the `IrradianceVolume` where it covers the point. Elsewhere it comes from what gives the reflection. A scene has one volume: the one with the lowest slot. It fades in over `blendDistance`, in meters from its faces, so you see no edge.

**How fine that light is** follows from the volume's `spacing`. Its probes stand at most that many meters apart, 2.5 by default, so a larger box has more of them. Closer probes show smaller changes of the light, and take longer to bake. A volume has at most 4096 probes (`IrradianceVolume::MAX_PROBES`), and 64 along an axis (`IrradianceVolume::MAX_RESOLUTION`). Where its box asks for more, they stand farther apart, and its card in the Inspector says how far.

**Screen-space reflections** (`RenderSettings::ssr`) go over both on what is nearly a mirror, such as water or a polished floor. They show only what is on the screen, the sky among it.

**Probes and the volume capture the scene by themselves,** so there is no button for it. They picture what never moves: the meshes with `movable` off, the terrain and its plants, and water, as it lies without waves. A new mesh has `movable` on, so turn it off on walls and furniture. What may move is left out, as its picture would stay behind when it leaves. The card of a probe or a volume says how many meshes in the box it leaves out.

- They do it when they are new, the nearest first. A scene can have more than 32 probes, and then the 32 that are nearest for their size are shown (`GLProbeArray::MAX_PROBES`).
- They do it again when their place, their box or the fixed world around them has changed and then held still. So a wall that you build or move in the editor, or that a game builds, is taken in without asking.
- When only the lights, the sky or what shades them changed, such as a tower between them and the sun that is gone, they are lit again.

**A light that casts shadows casts them in a capture too,** from what never moves. So a wall keeps a lamp's light out of the next room, in what that room's probe and the volume see. In a capture every lamp has its shadow, even one that finds no room for it in the frame ([Lights](#lights)). A light whose `shadows` are `None` shines through walls in both.

**A capture waits for what keeps changing.** A probe or a volume whose box holds a fixed mesh with a material that is animated in every frame keeps its first capture until the mesh rests or a light that reaches it changes. One that such a mesh shades keeps its light. A first capture waits for the fixed meshes in its box, and for those that shade it, until they are on the graphics card. So turn on `movable` for a mesh that gets a new asset in every frame. Water with waves, or with `movable` on, asks for no new picture when it is added or changed. It comes in as the pictures are next taken for another reason.

**To fill a room with a volume,** reach to the middle of its walls with the box, and make `blendDistance` shorter than half a wall's thickness. Keep `spacing` under the width of the smallest room, so that each room has probes of its own.

**The light of a volume goes through no wall,** if the wall never moves. As it is baked, the volume finds where walls stand between its probes, and each side of a wall takes light from its own side alone. So a closed room beside a lit one is dark, and one volume can hold a house and its yard. What comes in at a door or a window is what the probes in the room see of it, and round the end of a wall the light of the two sides blends. Light still goes through a wall that stands at a slant to the volume's box, more the thinner the wall is. So build along the axes what has to be dark. A room that only a window lights gets about a hundredth of the light of a sunny yard, so it looks black until the picture is as bright as the room needs: with a lamp, or with [`autoExposure`](using.md#render-settings).

**What glows lights a volume,** as a lamp does: a wide panel, and a thin neon tube too. That light is soft and casts no shadow. For a shadow, hang a lamp before the tube, and set the tube's `Mesh::seenBy` to `EyeOnly`, so that no capture counts its light a second time.

## Baked shadows

A `Baked` light has the shadows of fixed meshes baked into lightmaps, images that lie over the surfaces. So those shadows cost little in each frame, and their edges are as soft as the size of the light makes them (`sourceRadius`). The engine bakes them as the world loads, and again after a change has held still. Nothing is saved, and there is no button. What moves still casts a live shadow, so a character darkens a baked floor. Where the baked shadow's edge is soft it does not, so a lamp behind a door that moves shines round the door's edge: leave such a lamp on `Live`.

**The sky is baked too,** for everything that takes baked light, in a scene without a `Baked` light as well: how much of the sky each texel sees. That darkens the ambient light under a roof.

- **What takes baked light** is a fixed mesh (`Mesh::movable` off), a terrain chunk or a plant. Its mesh must have lightmap coordinates (`MeshAsset::lightmapUVs`), which the cook [makes for it](../pipeline/importing.md#lightmap-coordinates), and its material must be opaque. Cut-outs, glass, water and what moves are lit live.
- **At most four baked lights reach one place** (`GLLightmaps::CHANNELS`). Lamps that never light the same place do not count against each other, so a level can hold many of them. A directional light reaches every place. A light that finds no room stays live, and the log names it once.
- **Every baked light is one of the 256 that a frame lights** (`MAX_LIGHTS`), however far from the eye it is, and it is kept before a live one that is no sun. So a level with 256 of them has no live lamp and no torch, and the log says so.
- **The detail is the scene's.** `BakedLightSettings::detail` is how many texels a meter of a surface takes, 8 by default. Twice the detail takes four times the memory. A texel takes a byte for the sky, and one more for each baked light that can reach the same place, up to the four. The **Baked Light** card in the Inspector shows how many pages the scene takes, and their memory. A scene that would fill more pages than the lightmaps' array holds (`GLLightmapBaker::MOST_PAGES`) is baked at half the detail, halved again as often as it takes, down to `BakedLightSettings::LEAST_DETAIL`, and the log says so. What the least detail still leaves over is lit live, and the log says how many.
- **One mesh takes one page at the most,** which is 255 meters of a square floor at 8 texels a meter. A larger floor gets a coarser shadow, so make it of several meshes.
- **A bake is used only while it is true.** A baked light that moves is live until it holds still, and then it is baked again. A fixed mesh that moved is lit live. So is one that draws a level of detail with lightmap coordinates of its own.
- **A closed room sees no sky.** So its soft light comes from the irradiance volume. A reflection probe alone is not enough: with no volume, its picture shows the walls as the open sky would light them, and the room glows.
- **What is closer to a surface than a texel does not shade it.** That is an eighth of a meter at the default detail.

## Headers

- `src/engine/ecs/component/light/light.h` - `Light`, `findKeyLight`
- `src/engine/ecs/component/light/` - the probes and the irradiance volume
- `src/engine/ecs/settings/environment.h` - `Environment`, the sky and the sun
