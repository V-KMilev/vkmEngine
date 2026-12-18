# Inside the renderer

This page says how the engine draws a frame: what it hands to the graphics backend, and the passes that the backend runs in a fixed order. Read it before you change a pass, or the order of the frame.

Two pages go on from here. [Behind the loading screen](arrival.md) says how a world comes up before it shows, and [What the graphics card holds](gpu-memory.md) says how the assets are kept there. What a game sets is in [Rendering in a game](using.md), and what is drawn is in [What a frame draws](visibility.md). Lights, shadows and captures are in [Inside the lighting](lighting-inside.md).

## The seam

The renderer has two halves, with one seam between them. The engine's half builds a `RenderView` in each frame, which names no graphics API. The backend's half brings its copies on the graphics card up to date with that view, and runs a fixed list of passes in order. There is no render graph. The passes (`GLPass`) are the backend's own, and the engine never sees one.

**`RenderView`** (`system/render/render_view.h`) is all that the engine hands the backend, besides the asset graph (`ResourceManager`). It holds the frame's rect and clocks, the camera and the cull's product, the lights, probes, decals, outlines, particles, waves and bone palettes, the debug lines, the settings and the scene's environment, what draws over the world, and the world's epoch. Each field is documented on the struct. The engine sorts nothing that it draws but the decals. The backend sorts the rest into opaque, alpha-mask and transparent (`partitionDrawables`), and batches them by program, winding, material and mesh (`GLInstanceBatcher`).

**`RenderBackend`** (`render_backend.h`) is the engine's view of the backend. The editor's offscreen renders go through `EditorRenderHooks`, which only the editor's backend offers (`GLEditorBackend`).

## The frame

```
RenderSystem::update(FrameContext)
  |-- DebugDraw::collect          the frame's debug lines
  |-- RenderView::build(...)      borrow the frame's products; gather lights, probes, decals, particles, waves
  |-- backend.render(view, resources)              // GLBackend
        |-- the programs' lane: those built at startup checked as the driver is done with them, also where the view has no pixels
        |-- onWorldReplaced   drop every cache of a replaced world or asset graph
        |-- GLAssetMirror::sync      upload what the frame draws; the rest is owed to the assets' lane
        |-- Compiling: the chrome alone, and the frame ends there
        |-- the assets' lane (FrameWork::run): the uploads ahead of need, before the draws that read them
        |-- GLSky::follow     a bake of the sky's light begun where one is owed
        |-- GLBackend::advance   a world behind the loading screen brought on to its next stage, here and after each lane below
        |-- the frame's kind (kindOf): Hidden or World
        |-- World: the objects sent up, then GLBackend::drawWorld: shadow plan, opaque batch, the passes in order, the chrome last
        |-- the backend's lane: the sky's bake, the stand-ins, then what a covered world goes up by and its warming
        |-- the bakes (GLBackend::runBakes): once the world is warmed or in play, what the volume, the lightmaps and the probes begin, then their lane
        |-- Hidden: the chrome, the splash and the loading screen, over what the lanes drew
```

`GLBackend::render` (`src/backend/opengl/gl_backend.cpp`) is the authority for this order. Until the programs built at startup have compiled, a frame draws the chrome alone, the splash and the loading screen, over black (`GLBackend::drawChrome`).

## The OpenGL backend

**Targets.** `m_sceneHDR` is the geometry target: color, depth, the G-buffer, and the sky shut out of each surface. `m_sceneMS` is its multisampled twin, while MSAA is on. The lit color that later passes read is `GLFrameContext::scene`. `GLFrameContext::scratch` is one color target, free between uses. A target that only its pass reads is that pass's own.

**MSAA.** The geometry passes draw into `m_sceneMS`, and `GLResolvePass` resolves it. The post chain has one sample. Depth, the G-buffer and the sky shut out take one sample, as an average of two surfaces is neither of them. Color is averaged with the tonemap's weights, so one bright sample does not outweigh its pixel.

**Depth is reversed for the eye**: 1 at the near plane and 0 at the far one, in a 32-bit float buffer. Shadow maps keep near at 0 and far at 1.

**Previews.** `GLPreview` is a small forward and tonemap path of its own, for the editor's thumbnails and asset windows. It does not run the pass list. A request (`PreviewRequest`) is plain values, lit by the studio room (`GLStudio`) or by the scene's sky. How it is framed is the editor's ([Previews](../editor/cards-and-previews.md#previews)).

## The passes

`GLBackend`'s constructor builds the list `m_passes`, and the passes run from top to bottom. Each pass's header says what it does. A new pass goes after everything it reads ([Add a render pass](../recipes/add-a-render-pass.md)).

| # | Pass | Does |
|---|------|------|
| 1 | Water | The frame's water: its block, swell, ripples and shore ([water](../water/inside.md)) |
| 2 | DepthPrepass | Clears the scene target; early-Z for opaques and the G-buffer; the GPU occlusion cull when on |
| 3 | ResolveDepth | MSAA only: depth and G-buffer |
| 4 | GTAO | Ambient occlusion and bent normal, at half size |
| 5 | ClusterCull | Compute: lights into the Forward+ clusters |
| 6 | Shadow | The atlas and point cubes ([lighting](lighting-inside.md#shadow-atlas)) |
| 7 | FogCompute | Compute: the froxel fog volume ([Fog](#fog)) |
| 8 | Atmosphere | Compute, procedural sky only: sky-view table and aerial perspective |
| 9 | Skybox | The background, before geometry so transparents blend over it |
| 10 | Forward | The PBR programs: opaque, alpha-mask, then transparents; the reflection inputs and the sky shut out of each surface |
| 11 | Outline | The rims an `Outline` asks for |
| 12 | ResolveColor | MSAA only: color, reflection inputs, the sky shut out and depth |
| 13 | Particles | Cards and strips, depth-tested, soft against the scene |
| 14 | Reflections | Screen-space reflections over the probe or sky's |
| 15 | Decals | Projected boxes, lit as the surface under them: through the live shadow maps alone, by the sky its lightmap leaves it |
| 16 | Exposure | Compute, `autoExposure` only: a histogram of the lit scene |
| 17 | Bloom | Compute: bright-pass and mip chain |
| 18 | Composite | Bloom, exposure, tonemap, sRGB and the grade, or the host's debug view |
| 19 | Upscale | A scene smaller than the window, upscaled and sharpened |
| 20 | Grid | The editor's grid and axes |
| 21 | DebugLines | The debug lines over the tonemapped frame |
| 22 | UI | The screen-space UI |
| 23 | Splash | The startup logo over black |
| 24 | Loading | The loading screen when the host draws none of its own |

**The forward programs.** One fragment file, `shaders/opengl/scene/forward/pbr`, is built from modules by their job: `shading.glsl`, `lobes.glsl`, `direct_light.glsl`, `environment_light.glsl` and `output.glsl`. `GLForwardPrograms` builds a fixed set of variants of it. Within one variant, the material switches features at run time.

**One lit draw** draws with them (`drawLit`, `frame/draw/gl_lit_draw.h`), for the forward pass, a probe's capture and a preview. It sets the shared uniforms the first time it binds each program in a call, so no draw reads what another caller left. A program that a pass and a bake both use is compiled once and lent by `GLBackend`. Shared shader helpers are one include each, under `shaders/opengl/include/`. Use them rather than copy a function.

## Fades

The cull decides what fades ([What a frame draws](visibility.md#the-cull)). Only the eye's batches draw a fade (`MeshOf::Eye`): the object on a share of each pixel's samples, and its next level on the rest (`shaders/opengl/scene/forward/fade.glsl`). Under MSAA the resolve makes that a cross-fade. With one sample it thins the pixels.

## Fog

`GLFogPass` fills a froxel volume over the camera's frustum. It scatters every clustered light through its own shadow, and the light of the environment.

**No pass fogs the finished frame.** Everything drawn through the medium fogs itself, at its own depth, through `shaders/opengl/include/fog.glsl`. The lit programs take the fog from the forward pass and `LitInputs`, and the other passes through `bindFog`. A pass over the frame could only fog by the opaque surface behind, so a muzzle flash in thick fog would vanish. A new program that draws into the scene must take the fog too. The outline is the one that does not, as its color is fixed ([Outlines](using.md#outlines)).

## Bakes

The sky's light, the irradiance volume, the reflection probes and the lightmaps are not passes. They run inside `render()`, and share one shape:

- Each decides once a frame what it begins.
- Each is a job whose pieces are its steps, as many a frame as the budget allows, in play and under a cover alike ([Work ahead of need](../core/work-ahead-of-need.md)). The sky's job is in the backend's lane, and the others are in a lane of their own after it. So no frame pays for a whole bake.
- Each counts its units done of those owed (`progress()`), which `readiness()` sums.
- Each swaps its product in whole when it is done.

So the sky's steps run before the captures'. A sun that moves is followed as far as the budget goes: a bake that has painted its sky goes on to its end, and the next one starts from the sky as it is then.

The other three are captures of the world. Each is made from the fixed world in its region, lit by the lights that reach it, and by the sun past what shades it. The fixed world is digested by parts (`GLFixedWorld`): the objects, each worked out again only when it changes, and the materials and meshes they are drawn with, each once. So a material that changes in every frame costs a look at those alone. The volume and the probes read all that a material draws. The lightmaps and the captures' sun read only what cuts a shadow. What each one bakes is in [Inside the lighting](lighting-inside.md).

**In play a capture follows what it is made from.** A capture never made before is made as soon as the assets of its region and of what shades it are up (`GLFixedWorld::isUp`, `isShadeUp`), whatever else still waits. It is made again once what it is made from has rested for `CAPTURE_REST` (`CaptureSettle`), so a dragged mesh bakes once it is let go. A region whose look never rests, such as one with a material animated in every frame, has its first bake and no other until it rests. A volume or a probe whose light alone changed is lit again, once what shades it has rested, where that is the change. A bake under way goes on to its end, whatever changed since it began, but for a probe's (`GLProbeManager::endStaleBake`). That ends when its probe loses its layer, when the volume that lights it is baked again during a bake the probe needed, or when a probe is owed a bake during a refresh. Nothing waits for a bake in play, and a frame with no camera takes no piece of one.

**Behind the loading screen each capture is baked once**, in the stage that waits for it, from the world as the stage found it. It does not wait for anything to rest, as what moves in a world's first frames has moved by then. A probe is captured after the volume that lights it. What changes after the stage opened is followed in play.

`RenderBackend::readiness()` counts the units of the work under way: the startup programs, the uploads, the sky's bake, the stand-ins' items and every capture's steps. A covered world's objects and places and the warming's objects are counted by its stages ([Arrival](arrival.md)).

## Shader bindings

Every binding point and texture unit is one row of `VKM_GL_BINDINGS` in `convention/gl_bindings.h`. The row expands into the `GLBindings` constants that C++ binds with, and into the `#define`s that shaders read (`UBO_CAMERA`, `SSBO_LIGHTS`, ...) through the prelude ([Limits and the shader prelude](lighting-inside.md#limits-and-the-shader-prelude)). Every sampler takes its unit from a `layout(binding = ...)`.

A sampler's texture is bound at every draw where a path that its program's uniforms take reads it. No program declares a sampler that no path reads. A sampler that its switch turns off (`u_hasFog`, `u_hasIrradianceVolume`, `u_skyView`, ...) may find its unit empty. A driver's debug output notes that, as it checks every declared sampler whatever the uniforms. A driver may count a read past a return that the switch takes, so a switch guards its reads as a block.

The GPU tests (`tests/render/opengl/shaders.cpp`) fail on each of these:

- a program that reads two rows that share a unit;
- a draw that reads the unit of the env cube, the fog or the irradiance volume with nothing there, while the switch it reads it under is on, the draws of decals and particles among them;
- a program that still reads the unit when it is built again with that switch held off.

Every instanced draw has one shape: the attributes of each vertex, and one uint for each instance that names the object in the frame's storage buffers, read through `instanceObject()` (`shaders/opengl/include/instancing.glsl`). The Camera block (`shaders/opengl/include/camera.glsl`, `CameraUBO` in `gl_camera.h`) carries every fact about the eye.

## Key files

- `src/engine/system/render/render_system.h` - `RenderSystem`, owns the backend
- `src/engine/system/render/render_view.h` - `RenderView`; `data/` what it gathers
- `src/engine/system/render/render_backend.h` - `RenderBackend`
- `src/engine/system/render/editor_render_hooks.h` - `EditorRenderHooks`
- `src/backend/opengl/gl_backend.cpp` - the frame and the pass list
- `src/backend/opengl/convention/` - `gl_bindings.h`, `gl_depth.h`
- `src/backend/opengl/pass/` - one file per pass
- `src/backend/opengl/offline/` - the bakers
