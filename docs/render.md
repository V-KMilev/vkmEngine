# Render

Render draws the world. Many times a second it takes what the scene holds, its shapes, its lights and its sky, and makes the picture you see. Read this page before you set how a game looks, or before you work on the renderer.

## The ideas

- **A mesh and a material** make a thing visible. The mesh is its shape, made of triangles. The material is its surface: its color, how rough it is, whether it is metal or glass. A `Mesh` component puts the two on an entity.
- **A camera** is the eye. A frame is drawn through one camera of the scene, the active one. The `Camera` says how wide and how far it sees, and its entity says where it stands. A `FollowCamera` makes it follow a character.
- **A light** is a sun, a lamp or a spot. Where something blocks it, there is a shadow. A live shadow follows what moves. A baked one is worked out once, for lights and walls that stay where they are.
- **The sky** is a picture behind everything, and a light too. It lights what no lamp reaches, and shiny things reflect it.
- **A probe** stands in for the sky indoors. It records the light inside a box, such as a room, and what is in the box is lit by that.
- **A pass** is one step of the drawing. The passes run in a fixed order, and each builds on what those before it made.
- **The settings** say what the picture may cost: its resolution, its shadows, its effects. A game can let its player choose a tier, from Performance to Max.

## How a picture is made

```
 the scene ------> visibility ------> RenderView ------> the backend ------> the window
 meshes, lights,   what the camera    all that one       runs the passes on
 cameras, sky      can see            frame needs        the graphics card
```

**First the engine decides what to draw.** It leaves out each mesh that is outside the camera's view, or too small to see. A mesh can have coarser versions of itself, its levels, and gets the one that fits its distance. A second list holds every mesh, seen or not, because the shadow of one behind the camera may fall where it looks.

**Then it fills one package,** the `RenderView`. It holds the camera, the lists of objects, the lights, the particles, the settings and the rest of what the frame needs.

**The backend draws it, pass by pass.** There are about two dozen, and they do this:

1. **Depth.** The solid meshes are drawn for their distance and the way they face, so each later step knows what is in front.
2. **Shadows.** The scene is drawn from each light that casts live shadows, for its distance alone. A point is in shadow when something is nearer to the light.
3. **Light.** The sky is drawn, and over it each mesh, with its decals laid on it, lit by the lights that reach it. What you can see through, such as glass, comes last.
4. **Effects.** Particles and reflections go over that.
5. **The screen.** Light in the world has a far wider range than a screen can show. The exposure and a curve, the tonemap, bring it into range. Bloom and color grading are added here.
6. **On top.** The debug lines, and then the game's UI, are drawn last, at the full size of the window.

Much is kept from one frame to the next. A shadow is not drawn again while nothing in it moves, and the light of the sky and of the probes is worked out only when it changes, a little in each frame.

## The two halves

The engine's half never names a graphics API. It is everything up to the `RenderView`, and it hands that to a `RenderBackend`.

The backend is the other half. It keeps copies of the meshes, the materials and the textures on the graphics card, and sends one again only when it changed. It alone decides how to draw. Today there is one backend, for OpenGL.

So a new effect is a new pass, inside the backend. Another graphics API would be another backend, and no system of the engine would change. A server has no backend, and runs none of the systems that only work out what to draw.

## What it talks to

- **[ecs](ecs.md)** holds the meshes, the cameras and the lights, and says where each one stands and what is hidden.
- **[resource](resource.md)** holds the assets, and says which of them changed.
- **[animation](animation.md)**, **[terrain](terrain.md)**, **[water](water.md)** and **[particle](particle.md)** give it poses, ground, waves and particles.
- **[ui](ui.md)** gives it what is drawn over the world.
- **[physics](physics.md)** tells a camera that follows a character where the walls are.
- **[core](core.md)** gives it a share of each frame for work ahead of need, such as sending up textures.
- **[editor](editor.md)** draws through an eye of its own, and asks the backend for small pictures of assets.

## Go deeper

| To | Read |
|---|---|
| Set the look and the cost, place cameras, use outlines, decals and debug drawing | [Rendering in a game](render/using.md) |
| Place lights, set the sky, light a room, bake shadows | [Lighting a scene](render/lighting.md), or [step by step](recipes/light-a-scene.md) |
| Know what is drawn and what is left out | [What a frame draws](render/visibility.md) |
| Change the backend: the frame and the passes | [Inside the renderer](render/inside.md) |
| Know what a world waits for behind the loading screen | [Behind the loading screen](render/arrival.md) |
| Change how meshes, textures and materials are kept on the graphics card | [What the graphics card holds](render/gpu-memory.md) |
| Change how a surface is lit, or how shadows and probes are made | [Inside the lighting](render/lighting-inside.md) |
| Add a pass, or a setting that a pass reads | [Add a render pass](recipes/add-a-render-pass.md), [Add a render setting](recipes/add-a-setting.md) |
| See every field and setting | [Components](reference/components.md#render), [lights](reference/components.md#light), [materials](reference/materials.md), [settings](reference/settings.md) |

## Where the code is

- `src/engine/system/visibility/` decides what is drawn. Start with `visibility_system.h`.
- `src/engine/system/render/` has `render_view.h`, the package, `render_backend.h`, the line between the halves, and `render_system.h`, which hands one to the other.
- `src/engine/system/camera/` moves the cameras that follow, `src/engine/system/sky/` turns the sun, and `src/engine/system/debug_view/` draws the shapes that the editor shows.
- `src/engine/ecs/component/render/` and `src/engine/ecs/component/light/` hold the components.
- `src/backend/` holds the backend. `opengl/gl_backend.cpp` has the list of passes, and `opengl/pass/` has each of them.
- `shaders/` holds the programs that run on the graphics card.
