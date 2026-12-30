# Inside the renderer

This page says how the engine draws a frame: what it hands to the graphics backend, and the passes that the backend runs in a fixed order. Read it before you change a pass, or the order of the frame.

Two pages go on from here. [Behind the loading screen](arrival.md) says how a world comes up before it shows, and [What the graphics card holds](gpu-memory.md) says how the assets are kept there. What a game sets is in [Rendering in a game](using.md), and what is drawn is in [What a frame draws](visibility.md). Lights, shadows and captures are in [Inside the lighting](lighting-inside.md).

## The seam

The renderer has two halves, with one seam between them. The engine's half builds a `RenderView` in each frame, which names no graphics API. The backend's half brings its copies on the graphics card up to date with that view, and runs a fixed list of passes in order. There is no render graph. The passes (`GLPass`) are the backend's own, and the engine never sees one.

**`RenderView`** (`system/render/render_view.h`) is all that the engine hands the backend, besides the asset graph (`ResourceManager`). It holds the frame's rect and clocks, the camera and the cull's product, the lights, probes, decals, outlines, particles, waves and bone palettes, the debug lines, the settings and the scene's environment, what draws over the world, and the world's epoch. Each field is documented on the struct. The engine sorts nothing that it draws: it keeps the decals in the order they were added, between frames (`DecalTable`). The backend sorts the rest into opaque, alpha-mask and transparent (`partitionDrawables`), and batches them by program, winding, material and mesh (`GLInstanceBatcher`).

**`RenderBackend`** (`render_backend.h`) is the engine's view of the backend. The editor's offscreen renders go through `EditorRenderHooks`, which only the editor's backend offers (`GLEditorBackend`).

## The frame

```
RenderSystem::update(FrameContext)
  |-- DebugDraw::collect          the frame's debug lines
  |-- RenderView::build(...)      borrow the frame's products; gather lights, probes, decals, particles, waves
  |-- backend.render(view, resources)              // GLBackend
        |-- onWorldReplaced   drop every cache of a replaced world
        |-- GLAssetMirror::sync      upload what the frame draws; the rest is owed to the assets' lane
        |-- the images' lane: the pictures that the splash and the loading screen draw
        |-- the programs' lane: those built at startup checked as the driver is done with them, the one step that also runs where the view has no pixels
        |-- Compiling: the chrome alone, and the frame ends there
        |-- the assets' lane (FrameWork::run): the uploads ahead of need, before the draws that read them
        |-- GLSky::followClouds, GLSky::follow     a new dome of clouds and a bake of the sky's light begun where one is owed, and the light shown faded to a bake that is done
        |-- GLBackend::advance   a world behind the loading screen brought on to its next stage, here and after each lane below
        |-- the frame's kind (kindOf): Hidden, World, or Blank where no camera is active
        |-- World (GLBackend::drawWorld): the objects sent up, shadow plan, opaque batch, the passes in order, the chrome last
        |-- the backend's lane: the clouds, the sky's bake, the stand-ins, then what a covered world goes up by and its warming
        |-- the bakes (GLBackend::runBakes): once the world is warmed or in play, what the volume, the lightmaps and the probes begin, then their lane
        |-- Hidden (behind the loading screen, under the splash until its last fade, or while the stand-ins are owed): the chrome over what the lanes drew
        |-- Blank: the game's UI over black, and the chrome over it
```

`GLBackend::render` (`src/backend/opengl/gl_backend.cpp`) is the authority for this order. Until the programs built at startup have compiled, a frame draws the chrome alone, the splash and the loading screen, over black (`GLBackend::drawChrome`).

## The OpenGL backend

**Targets.** `m_sceneHDR` is the geometry target: color, depth and the G-buffer. `m_sceneMS` is its multisampled twin, while MSAA is on. The lit color that later passes read is `GLFrameContext::scene`. `GLFrameContext::scratch` is one color target, free between uses. A target that only its pass reads is that pass's own.

**MSAA.** The geometry passes draw into `m_sceneMS`, and `GLResolvePass` resolves it. The post chain has one sample. Depth and the G-buffer take one sample, as an average of two surfaces is neither of them. Color is averaged with weights that fall as a sample is brighter, so one bright sample does not outweigh its pixel.

**Depth is reversed for the eye**: 1 at the near plane and 0 at the far one, in a 32-bit float buffer. Shadow maps keep near at 0 and far at 1.

**Previews.** `GLPreview` is a small forward and tonemap path of its own, for the editor's thumbnails and asset windows. It does not run the pass list. A request (`PreviewRequest`) is plain values, lit by the studio room (`GLStudio`) or by the scene's sky. How it is framed is the editor's ([Previews](../editor/cards-and-previews.md#previews)).

## The passes

`GLBackend`'s constructor builds the list `m_passes`, and the passes run from top to bottom. Each pass's header says what it does. A new pass goes after everything it reads ([Add a render pass](../recipes/add-a-render-pass.md)).

| # | Pass | Does |
|---|------|------|
| 1 | Water | The frame's water: its block, swell, ripples and shore ([water](../water/inside.md)) |
| 2 | DepthPrepass | Clears the scene target; early-Z for opaques, the G-buffer and what decals land on; the GPU occlusion cull when on |
| 3 | ResolveDepth | MSAA only: depth, G-buffer and what decals land on |
| 4 | GTAO | Ambient occlusion and bent normal, at half size |
| 5 | ClusterCull | Compute: which lights and probes reach each Forward+ cluster |
| 6 | Decals | Every decal's box into the decal layers; compute, with an alpha-masked or see-through surface drawn: the decals into the cells of a grid over them ([Decals](#decals)) |
| 7 | Shadow | The atlas, the sun's layers and the point cubes ([lighting](lighting-inside.md#shadow-atlas)) |
| 8 | FogCompute | Compute: the froxel fog volume ([Fog](#fog)) |
| 9 | Atmosphere | Compute, procedural sky only: sky-view table and aerial perspective |
| 10 | Skybox | The background, before geometry so transparents blend over it |
| 11 | Forward | The PBR programs: opaque, then alpha-mask; each surface with its decals laid; the reflection inputs |
| 12 | UnderGlass | With particles behind a see-through surface only: the depth of the nearest one at each pixel, and the particles farther than it |
| 13 | Transparent | The PBR programs: what can be seen through, farthest first by the middle of each one's box |
| 14 | Outline | The rims an `Outline` asks for: a multi-draw a run of rims that share a program, a winding and a page |
| 15 | ResolveColor | MSAA only: color, reflection inputs and depth |
| 16 | Particles | Cards and strips, depth-tested, soft against the scene: all of them, or what UnderGlass left |
| 17 | Weather | The deep snow and its tracks for the next frame; then the drops and the flakes round the eye, and the splashes ([rain and snow](../weather/inside.md#the-rain-and-the-snow)) |
| 18 | Reflections | Screen-space reflections over the probe or sky's |
| 19 | Exposure | Compute, `autoExposure` only: a histogram of the lit scene |
| 20 | Bloom | Compute: bright-pass and mip chain |
| 21 | Composite | Bloom, exposure, tonemap, sRGB and the grade, or the host's debug view |
| 22 | Upscale | A scene smaller than the window, upscaled and sharpened |
| 23 | Grid | The editor's grid and axes |
| 24 | DebugLines | The debug lines over the tonemapped frame |
| 25 | UI | The screen-space UI |
| 26 | Splash | The startup logo over black |
| 27 | Loading | The loading screen, in the host's viewport |

**The forward programs.** One fragment file, `shaders/opengl/scene/forward/pbr`, is built from modules by their job: `shading.glsl`, `lobes.glsl`, `direct_light.glsl`, `environment_light.glsl` and `output.glsl`. `GLForwardPrograms` builds a fixed set of variants of it. Within one variant, the material switches features at run time.

**One lit draw** draws with them (`drawLit`, `frame/draw/gl_lit_draw.h`), for the forward pass, a probe's capture and a preview. It sets the shared uniforms the first time it binds each program in a call, so no draw reads what another caller left. A program that a pass and a bake both use is compiled once and lent by `GLBackend`. Shared shader helpers are one include each, under `shaders/opengl/include/`. Use them rather than copy a function.

## Decals

A decal is laid on a surface in the forward programs, before the surface is lit (`layDecals`, `shaders/opengl/include/decals.glsl`). So it is lit as the surface is, and no lit draw is made for one. Which surfaces take it which way:

- **What the prepass draws**, the opaque bucket, takes its decals from one draw of every decal's box (`GLDecalPass`, `shaders/opengl/scene/decal`), made before the forward pass. A box's back faces cover what it holds, so it lands from inside its box as from outside. Each pixel's surface comes from the resolved depth and the G-buffer, which holds its normal and what decals land on it (`shaders/opengl/include/scene_gbuffer.glsl`). The draw blends each decal over the older ones into three targets the scene's size (`GLDecalLayers`): color, normal, and roughness, metallic and occlusion, each a premultiplied sum and the share of the surface it covers. The forward programs read their pixel's: the third layer first, as every decal covers as much of it as of the others, and the other two only where it is covered. So a pixel pays for the decals whose boxes cover it, and the frame thread for one draw, whatever the count.
- **What the prepass skips**, the alpha-masked and see-through surfaces, lays its decals as it is drawn, from the cells of a grid over them. Such surfaces cover few pixels.

A frame whose decals all lie out of sight lays none: the Decals pass draws and bins nothing (`GLDecalBins::shown`).

Both compute a decal's layer through one function (`decalLayer`), and both lay a decal over the older ones, so the two look the same. The box draw takes a map's level of detail from the world steps to the pixels beside each one, the shorter step on each axis, so a step across an edge does not blur it; the forward programs take the screen's derivatives. Under MSAA, the box draw lays on each pixel's first sample, as the screen-space passes read it: where a silhouette splits a pixel, the surface of its other samples takes the first one's decals there.

**The table.** `RenderSystem` keeps the scene's decals between frames in a `DecalTable` (`system/render/decal_table.h`): a record (`DecalData`) for each `Decal`, in the order they were added. Each frame it compares every decal's world matrix, fields and hidden state with what its record was made from, shared with the pool once that pays, and redoes only the records that changed. A removed or hidden decal leaves a gap that lays nothing, and the table packs once the removed ones' gaps outnumber the decals. The table counts its changes and keeps the range of records the last one rewrote (`DecalSet`). A reader keeps the count it last took: at the same count it copies nothing, one change behind it copies that range, and further behind, or from another world, it copies every record. So a decal that lies still costs a compare a frame, a splat that lands copies one record, and a reader that skipped frames is still right.

**The cells.** In a frame with an alpha-masked or see-through surface, the Decals pass bins the decals drawn into the cells of a grid over those in sight: the box around the decals, cut to the box around the view's frustum (`GLDecalBins::gridFor`). A box out of it sets no bit. A cell is as wide as the median of the decals' widest sides, so a decal no wider reaches at most two cells along each axis. Where cells that wide would number more than `GLDecalBins::mostCells`, eight a decal up to what the least storage block holds, they widen until they fit: the cells grow with the decals, not with how far apart they lie. The table keeps the box around the decals and the median (`DecalSet::bounds`, `size`): the box grows with each record redone, and both are measured again when the table packs, or when the decals that lay double or halve. One work group a decal sets, in every cell its box's world bounds reach, its bit and its word's bit in the cell's summary, its invocations sharing the cells. A fragment finds its cell from its world point, walks the cell's bits, newest decal first, and stops once what it has laid covers the rest. It reads a decal's box alone until the box holds it. Only the forward programs built with `DECAL_CELLS` walk the cells, and a draw takes them only in a frame that binned: the opaque bucket's programs read the box draw's layers alone, so a draw does not pay for the walk it never runs.

**What both read** (`GLDecalBins`): the decals' records, which stay on the GPU and take what changed through the frame's ring and a copy on the GPU, so no write waits for it; their materials' factors, which go up each frame; and the decal arrays. The cells are laid out for the most decals a frame has drawn since they were made, a power of two, with room for `mostCells` of them, and are cleared each frame that bins. A frame draws at most `Config::MAX_DECALS`, the largest power of two of the work groups that GL promises a dispatch, as the binning takes one a decal. Past it, the newest are drawn.

**What a decal costs a draw.** The opaque programs read the box draw's layers behind a uniform switch, so the same programs draw a frame with decals and one without. A program pays for the code it holds in every draw, run or not, so that read costs each opaque draw a little, decals or none. Two ways around it were measured and dropped: splitting each draw by whether a decal's box reaches it cost the frame thread more than it saved the GPU, and a second set of programs for frames without decals saved too little to pay for five more programs and a change of program when the first decal lands.

**The decal arrays** (`GLAssetMirror::decalMaps()`, a `GLLayerMaps`) hold a layer for each material the frame's decals lay: its albedo map, kept sRGB with its alpha, in one array, and its normal map's x and y beside its roughness and metallic in the other. A material keeps its layer while decals lay it, and one that no decal lays gives its layer to the next, which draws none of the maps left there. The Fills job fills them, as it does a layered material's arrays, which are packed the same way but for the color's alpha: a layer's occlusion, where a decal has its shape. Each array is as large as its largest map, halved until it fits a texture page. A decal waits until its layer holds every map its material has, so it lands whole. Past `GLTexturePages::MOST_LAYERS` materials in a frame, the rest lay their factors alone.

## Fades

The cull decides what fades ([What a frame draws](visibility.md#the-cull)). Only the eye's batches draw a fade (`MeshOf::Eye`): the object on a share of each pixel's samples, and its next level on the rest (`shaders/opengl/scene/forward/fade.glsl`). Under MSAA the resolve makes that a cross-fade. With one sample it thins the pixels.

## Fog

`GLFogPass` fills a froxel volume over the camera's frustum with [what the weather has in the air](../weather/inside.md#the-air), out to where the thinnest fog hides nearly everything. It scatters every clustered light through its own shadow, and the light of the environment. A lamp's light is integrated along the part of the view ray that each froxel holds, a spot's along what its cone holds of that part, so a glow does not flash where a froxel's center meets the lamp. The sun's shadow is read at several places along that part, so a thin shaft of sunlight does not blink as the eye moves.

**The volume holds its slices twice:** of all the air, and of the fog alone that lies under a roof too. A froxel far off is meters deep, so the one that holds a ceiling holds some of the air over the roof as well. So a surface under a cover takes all of the air only as far as the way to it lies open, and from there on what lies indoors (`coveredWay` in `shaders/opengl/include/open_sky.glsl`, `localFogUnder` in `fog.glsl`). The air from outside reaches a meter in under every cover, so a wall stands in it under its own eaves.

**No pass fogs the finished frame.** Everything drawn through the medium fogs itself, at its own depth, through `shaders/opengl/include/fog.glsl`. The lit programs take the fog from the forward pass and `LitInputs`, and the other passes through `bindFog`. A pass over the frame could only fog by the opaque surface behind, so a muzzle flash in thick fog would vanish. A new program that draws into the scene must take the fog too. The outline is the one that does not, as its color is fixed ([Outlines](using.md#outlines)).

## Bakes

The sky's light, the irradiance volume, the reflection probes and the lightmaps are not passes. They run inside `render()`, and share one shape:

- Each decides once a frame what it begins.
- Each is a job whose pieces are its steps, as many a frame as the budget allows, in play and under a cover alike ([Work ahead of need](../core/work-ahead-of-need.md)). The sky's job is in the backend's lane, and the others are in a lane of their own after it. So no frame pays for a whole bake.
- Each counts its units done of those owed (`progress()`), which `readiness()` sums.
- Each puts its product in place whole, when it is done.

So the sky's steps run before the captures'. A sun that moves is followed as far as the budget goes: a bake that has painted its sky goes on to its end, and the next one starts from the sky as it is then.

The other three are captures of the world: of their region, lit by the lights that reach it, and by the sun past what shades it. They hold the fixed world alone, but for water, which the volume and the probes picture as it lies without waves (`ObjectDraw::inCaptures`). The fixed world is digested by parts (`GLFixedWorld`): the objects, each worked out again only when it changes, and the materials and meshes they are drawn with, each once. So a material that changes in every frame costs a look at those alone. The volume and the probes read all that a material draws, and the color of each object. The lightmaps and the captures' sun read only what cuts a shadow. What each one bakes is in [Inside the lighting](lighting-inside.md).

**In play a capture follows what it is made from.** A capture never made before is made as soon as the assets of its region and of what shades it are up (`GLFixedWorld::isUp`, `isShadeUp`), whatever other assets still wait. It is made again once what it is made from has rested for `CAPTURE_REST` (`CaptureSettle`), so a dragged mesh bakes once it is let go. A region whose look never rests, such as one with a material animated in every frame, has its first bake and no other until it rests. A volume or a probe whose light changed is lit again even then, once what shades it has rested, where that is the change. A bake under way goes on to its end, whatever changed since it began, but for a probe's (`GLProbeManager::endStaleBake`). That ends when its probe loses its layer or the probes' resolution changes, when the volume that lights it is baked again during a bake the probe needed, or when a probe is owed a bake during a refresh. Nothing waits for a bake in play, and a frame with no camera takes no piece of one.

**Behind the loading screen each capture is baked once**, in the stage that waits for it, from the world as the stage found it. It does not wait for anything to rest: a world played alone stands still by then ([The fixed step](../core/frame.md#the-fixed-step)). A probe is captured after the volume that lights it. What changes after the stage opened is followed in play. A world with the same fixed world as the one it replaces, as after a restart, keeps that one's bakes (`GLBackend::onWorldReplaced`).

`RenderBackend::readiness()` counts the units of the work under way: the startup programs, the uploads, the sky's bake, the stand-ins' items and every capture's steps. A covered world's objects and places and the warming's objects are counted by its stages ([Arrival](arrival.md)).

## Shader bindings

Every binding point and texture unit is one row of `VKM_GL_BINDINGS` in `convention/gl_bindings.h`. The row expands into the `GLBindings` constants that C++ binds with, and into the `#define`s that shaders read (`UBO_CAMERA`, `SSBO_LIGHTS`, ...) through the prelude ([Limits and the shader prelude](lighting-inside.md#limits-and-the-shader-prelude)). Every sampler takes its unit from a `layout(binding = ...)`.

A sampler's texture is bound at every draw where a path that its program's uniforms take reads it. No program declares a sampler that no path reads. A sampler that its switch turns off (`u_hasFog`, `u_hasIrradianceVolume`, `u_skyView`, ...) may find its unit empty. A driver's debug output notes that, as it checks every declared sampler whatever the uniforms. A driver may count a read past a return that the switch takes, so a switch guards its reads as a block.

The GPU tests (`tests/render/opengl/shaders.cpp`) fail on each of these:

- a program that reads two rows that share a unit;
- a draw that reads the unit of the env cube, the fog, the irradiance volume or the decal arrays with nothing there, while the switch it reads it under is on, the draws of particles among them;
- a program that still reads the unit when it is built again with that switch held off.

Every instanced draw of meshes has one shape: the attributes of each vertex, and one uint for each instance that names the object in the frame's storage buffers, read through `instanceObject()` (`shaders/opengl/include/instancing.glsl`). What may differ between the objects of one draw is read by that uint, as an object's color is (`objectColor()`), so it splits no draw. The Camera block (`shaders/opengl/include/camera.glsl`, `CameraUBO` in `gl_camera.h`) carries every fact about the eye.

A draw that makes its own vertices, such as a water grid's, draws through `GLRestVertices` (`gl_mesh_pool.h`) when its program also draws meshes, so the driver builds that program for one vertex input and not two.

## Key files

- `src/engine/system/render/render_system.h` - `RenderSystem`, owns the backend
- `src/engine/system/render/render_view.h` - `RenderView`; `data/` what it gathers
- `src/engine/system/render/decal_table.h` - `DecalTable`, the scene's decals kept between frames
- `src/engine/system/render/render_backend.h` - `RenderBackend`
- `src/engine/system/render/editor_render_hooks.h` - `EditorRenderHooks`
- `src/backend/opengl/gl_backend.cpp` - the frame and the pass list
- `src/backend/opengl/convention/` - `gl_bindings.h`, `gl_depth.h`
- `src/backend/opengl/pass/` - one file per pass
- `src/backend/opengl/offline/` - the bakers
