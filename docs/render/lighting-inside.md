# Inside the lighting

This page says how the renderer lights a surface: its direct light, its shadows, and the light that comes from all around. Read it before you change a light, a shadow or a probe in the renderer.

What a scene sets is in [Lighting a scene](lighting.md). Where each step runs in the frame is in [the passes](inside.md#the-passes).

## Shading model

The forward fragment shader is `shaders/opengl/scene/forward/pbr/`. Its lobes are in `shaders/opengl/scene/forward/lobes.glsl`, and the BRDF terms in `shaders/opengl/include/brdf.glsl`.

- **Direct light** is Lambert's diffuse and a GGX specular, with the height-correlated Smith term and Schlick's Fresnel. The specular makes up for light that scatters more than once, so a rough metal is not too dark. The sun is a disc, and a point or a spot is a sphere of its `sourceRadius`.
- **Optional lobes** are switched on at run time by the material's values: transmission, clearcoat, subsurface, sheen and alpha test. A material that uses none of them draws with a plain program, compiled without them but for the alpha test, which every program has.
- **A double-sided material** draws with culling off, and a back face is lit as a face of its own.
- **Ambient occlusion.** The indirect light takes the strongest of three: the material's AO, GTAO, and a fixed surface's baked sky. They usually describe the same crease, so they are not multiplied. GTAO works a viewmodel out apart from the world: through its own projection, over a shorter radius, and neither occludes the other (`shaders/opengl/light/gtao/depth_chain.glsl`).
- **Horizon occlusion** fades a normal-mapped reflection that points below the surface.

## Forward+ clusters

The view's frustum is cut into clusters: `CLUSTER_X` by `CLUSTER_Y` tiles of the screen, by `CLUSTER_Z` slices of depth. The ClusterCull pass marks what reaches each cluster, a bit for each light and for each reflection probe of the frame. A surface and a particle take only the lights of the cluster they lie in, and a froxel, a cell of the fog, those of the clusters it spans (`nextLight` in `shaders/opengl/include/cluster_grid.glsl`). A surface and a particle take its probes the same way (`clusterProbes`), so a probe costs only the pixels near its box. The fog and the captures take no probe.

A frame lights at most `MAX_LIGHTS`, the size of the light buffer. Past that, the view keeps the key light, then the directional lights, then those that a lightmap bakes, wherever they are, and then those whose reach comes nearest the eye. It keeps them in the order it gathered them. The log says once that the rest are left out, and once where the first three kinds take every place, because then no other light shines.

## Shadow atlas

There are three stores of depth. Their counts are in `storage/light/gl_shadow_atlas.h`, and `RenderSettings::shadowResolution` is the edge of a sun layer.

- **The sun's layers** hold what is fixed under the sun, one layer for each cascade. A layer lies on a grid fixed in the world, so a fixed shadow never swims. As the eye walks, only the strip it uncovers is drawn (`GLSunLayerCache`). A layer draws each fixed caster at the level of detail that its texel picks, not the eye's (`MeshAsset::distanceSpanning`, `RenderObjects::meshAt`). So the levels that the eye picks as it walks redraw nothing.
- **The 2D atlas** holds what moves under the sun, one tile for each cascade, and the spots' shadows. A spot's tile is sized by how much of the screen its cone covers (`GLShadowPlan::build`). A pixel takes the darker of the sun's tile and the sun's layer. While a viewmodel is in view under the sun, the atlas has a tile for it too. That tile shares one of the atlas's squares with the last spot's, so each of the two is at most half the largest.
- **A cube-map array** holds each shadowed point light, and each spot too wide for one map (`castsThroughCube`).

**A viewmodel's meshes read its own tile in place of the cascades' tiles.** The tile fits round those of them that are in view. It holds their own casters, which are in no other tile, and everything that moves between them and the sun (`RenderObjects::viewmodelCasters`). The body that the eye does not see is left out. It stands where the viewmodel is held and plays clips of its own, so its shadow would wander over the viewmodel. Under a lamp or a spot it does shade the viewmodel: such a light has one map, which cannot tell that body from a wall. The particles of a viewmodel take their shadow as all particles do, so that body shades them under any light.

A fixed caster that comes, goes, moves, gets other levels or is drawn from other copies (`GLCasterLook`) makes stale the steps of the sun's window that it covered and covers now. Those steps are cleared in every layer in that frame, and the casters that reach them are drawn again. A layer that they cover whole is drawn whole. A caster deeper than the layers span has them drawn whole, deep enough for it.

`GLShadowPass` draws the shadows. The casters come from the whole scene, not only what the eye sees, and are culled for each tile and face on the thread pool. A caster too small to leave more than a smudge is left out (`MIN_CASTER_TEXELS`), but for the viewmodel's tile, which is seen from close by. A tile whose casters and matrix did not change is kept (`ShadowCasterBatch::signature`), so a still view draws no shadow again. A cut-out caster cuts its shadow by its alpha once its map is up, and casts as a solid until then (`GLMaterial::cutsItsShadow`). A see-through one casts a share of its texels, as large as the share of the light that its opacity and its transmission stop, so clear glass casts no shadow.

- **Bias** is one pair of values, in texels of each light's map, for every light (`Light::SHADOW_BIAS`, `SHADOW_NORMAL_BIAS`).
- **Filtering** is Castano's PCF, three texels wide. It is placed by where the point lies in its texel, so an edge glides rather than steps (`filterAxis` in `shaders/opengl/include/shadows.glsl`). Nothing is rotated for each pixel, as that grain would need a temporal filter to remove. The sun's tiles take one compare instead where the sun has no size or soft shadows are off (`RenderSettings::softShadows`). A point in the air, such as a fog cell's or a particle's, takes one compare a map, as no surface there shows the map's texels.
- **Cascades** split by a logarithm from a fixed distance (`CASCADE_NEAR`), and blend across each split. So a larger `shadowDistance` costs the far field, not the foreground.

## The sky's light

`GLSky` keeps the image-based lighting of the scene's sky, which `GLIBLBaker` makes: an environment cube, an irradiance cube, and a prefiltered cube with one roughness for each mip. The BRDF table is an engine image (`assets/lut/brdf_dfg.png`), which `GLIBL` reads once. Each change of the sky is baked into a second set, a step a piece in the backend's lane, and swapped in whole. An HDR sky is a texture of the project (`SkySettings::hdrPath`), loaded with its world. A scene with no sky bakes nothing.

**The procedural sky** is Hillaire's, from four tables in `GLAtmosphere`. The transmittance and multiple-scattering tables are drawn again when the air changes. The Atmosphere pass draws the aerial-perspective volume and the sky-view table in every frame. Surfaces take the aerial perspective with the fog. The night is `shaders/opengl/include/night_sky.glsl`. Only the skybox draws the stars, as the prefiltered cubes would smear them.

## What a capture is lit by

The irradiance volume and the reflection probes are pictures of the scene (`GLSceneCapture`), so they pass on whatever lights a surface in them. If the open sky lit a wall in a capture, every probe in a sealed room would see that light through the plaster. So a surface in a capture takes its ambient light from the volume where the volume covers it, and from the sky only outside it. The sky is captured as strong as `SkySettings::intensity` makes it, so what reads a capture scales nothing: only the sky's own cubes are scaled as they are read.

- **The volume is gathered in bounces** (`GLIrradianceBaker::BOUNCES`). In the first, the surfaces inside it take only the lights, the shadowed sun and their own emission. Each later bounce lights them from the grid of the one before. So the sky enters a room only through its openings. The volume keeps what each of its probes sees, as patches of surface, so a change of light lights it again without drawing the scene again. What a patch takes from a lamp is the mean over the whole patch, so a lamp close to a wall lights the volume alike wherever along the wall it hangs. A bake whose grid has another size first makes the targets it draws into, one target a piece.
- **A probe of the volume is drawn finer than it is kept.** Each patch of surface is made of several rays (`GLIrradianceBaker::SURFEL_RAYS`). It lies where the middle one lands, and it emits the mean of what they all see. So a thin thing that glows, such as a neon tube, gives each probe its share. The cube that a probe is drawn on is turned a little, so that no wall lies along its rows (`GLSceneCapture::surfelView`). A tube along the wall of a room would otherwise lie along the rows of rays, and fill a whole row or none of it.
- **Probes are captured after the volume**, lit by it, at one face size (`RenderSettings::probeResolution`). A probe is captured a step a piece in the captures' lane, into a staging layer, which is copied in whole when it is done. A probe compares the lights that reach its region, so a moving lamp refreshes only the probes it can light. A probe that was refreshed rests before its next refresh (`CAPTURE_REST`).
- **The arrays hold `GLProbeArray::MAX_PROBES` probes.** Of more, the nearest to the eye for their size are kept. A probe placed past the arrays' room shows nothing until the arrays have grown, and the others keep their bakes meanwhile. The arrays grow in pieces of the same job, between two bakes (`GLProbeArray::step`).
- **Behind the loading screen each capture is baked once**, from the world as it stood when its stage opened. Its probes take the arrays' layers before any placed since. What changes after that is followed in play ([Bakes](inside.md#bakes)). Every bake and relight waits for the sky's light that the world asked for first, as that light would change the light in view when it lands.
- **The sun moves in steps** (`sunStep`), the same for the sky's bake and for every capture.
- **A capture has the shadows of its sun and its lamps** (`GLCaptureShadow`), cast by what is fixed. The sun casts through one hard map over the captured region, drawn again when the sun, the region or what shades the region changes. A lamp or a spot that reaches the region casts through a cube of its own (`GLLampCubes`), as fine as a probe's faces. So there is no limit on how many lamps cast in a capture, as there is in the frame. The cubes are drawn one a piece, before the faces or the bounces that read them. A cube is kept for the next capture that the lamp reaches, until the lamp moves, something fixed in its reach changes, or a capture that other lamps reach needs the room. The volume has cubes of its own and the probes share theirs, so a capture of each can be under way without taking the other's. A capture draws each mesh as it was given, whatever level of detail the eye picked.
- **A capture takes the lights once** (`GLCaptureShadow::setLights`): a probe before its first face, and the volume before its first bounce. So all the faces, or all the bounces, are lit alike, and a lamp that is carried asks for one cube a capture. What changes meanwhile lights the next.
- **What shades a capture is part of its light.** One rule finds the fixed casters between the sun and a capture's box, however far off they are (`ShadedRegion`). The sun's map draws them, and `GLFixedWorld::shadeDigest` digests them. What stands in the reach of a lamp that casts (`lampBounds`) counts too. So when a far tower moves, the volume is lit again and the probes it shaded are refreshed, as for a light that changes. A change anywhere else costs neither. A new shade is taken once it has rested for `CAPTURE_REST`, or with any other change of light (`FollowedLight`). So a caster whose material fades lights nothing again until it has faded. The tower itself stays in what the captures saw of the world past their region (`captureRegion`), until they are captured again for another cause.

## Baked light

`GLLightmapBaker` bakes the shadows of the baked lights and the sky's share into lightmaps (`GLLightmaps`). It bakes on the GPU, in pieces in the captures' lane ([Work ahead of need](../core/work-ahead-of-need.md)), and holds the sizing and the schedule. Its parts run in order, each counted in the meter of its kind of work (`GLLightmapBaker::next`).

- **A pass goes over a run**: the rows of a page that one cell's receivers take. So a bake takes as long as its world is large. A pass is taken in whole bands of `GLLightmapBaker::BAND_ROWS` rows, the programs' group, so no group reaches rows that another took. The pages' further levels are made a layer at a time, and the new set is shown with the last.
- **A baked light that came or moved** bakes its channel again, with the lights that share it, over a copy of the shown pages. Each layer is cleared before the copy, so the driver never has to make it drawable on the CPU.
- **A draw binds the places of only the receivers it draws** (`GLLightmaps::bindBakingObjects`). So it costs the same however many objects the frame holds.
- **Receivers and casters are drawn as the meshes they were given**, not at the eye's level of detail. So the bake does not depend on where the eye stood.
- **A receiver reads its square** only while it is as it was baked: fixed, in place, and drawing its mesh or one on that mesh's charts (`MeshAsset::chartsOf`, `GLMesh::readsChartsOf`).
- **Where the bake says lit, the live shadow map decides**, so what moves still casts a shadow. The rule is `directLight` in `shaders/opengl/scene/forward/direct_light.glsl`.
- **A probe measures the sky's share** at its center from its own capture (`shaders/opengl/offline/probe_sky`), so it agrees with the lightmaps.

**The maps are sized in meters.** A receiver takes as many texels as its surface holds at the scene's detail (`BakedLightSettings::detail`). The receivers are halved at their median into cells, until a map twice as fine as their texels shows each cell whole. The sun and the sky light each cell through maps of its own, so a wider world takes more cells, and none is coarser. A sun's map reaches past its cell as far as the widest penumbra that falls on it. The sky's maps span only the depth of their cell, and what stands above the cell is drawn at its top. A lamp's map is twice as fine as the receivers' texels where its light ends.

**A page takes a byte a texel for the sky, and one for each channel in use.** Its layers lie one after another in one array (`GLLightmaps::layerOf`). So a level that the sun alone lights takes two bytes a texel, and one where four lights meet takes five. A light that comes to a channel past the shown pages' last bakes into pages with a layer more. A pixel reads the layer of each baked light that reaches it.

**Lights share channels** where their reach does not meet (`GLLightmapBaker::assignChannels`). A light that is shown as it stands keeps its channel. The others take their last one, or the first that no light they meet has.

**A bake begins on the CPU alone**, with the plan's four parts (`GLLightmapBaker::PLAN_PARTS`): the receivers' squares, their cells and places on the pages, an index of the fixed objects by key, and the lights' channels with the order their maps are drawn in. The bake moves the index with the objects as the cull gives them other indices. Then the set's pages are made. Where the places would pass the array's layers, they are taken again at half the detail, a piece each time. The objects' places follow, a piece at a time (`GLHeldObjects::PIECE` objects). A bake of some channels alone, whose objects lie where the shown set's do, begins at the index and places none. No part of the plan is split further. So a part that costs more than the frame's budget in play runs alone, as the frame's first piece, and that frame is late by as much.

## Limits and the shader prelude

The limits that both C++ and the shaders use live with their owners. `MAX_LIGHTS`, which a game may count on, is in `src/engine/system/render/render_limits.h` (`Config::`). The backend's own sizes are in its classes, such as `GLClusterGrid` and `gl_shadow_atlas.h`. `shaderConstants` (`gl_shader_constants.h`) writes them all out as GLSL from the C++ constants themselves. `Vkm::OpenGL::setShaderSources` puts that text under the `#version` of every stage. So a shader uses `MAX_LIGHTS` with nothing to include or keep in step. The same prelude carries the bindings ([Shader bindings](inside.md#shader-bindings)) and the render-mode and tonemap enums.

Never define a prelude constant again in a shader. GLSL rejects the second definition, and that keeps a shader from holding its own copy.

## Key files

- `src/engine/system/render/data/light_data.h` - `LightData`, `lowestSlotDirectionalCaster`
- `shaders/opengl/include/shadows.glsl` - shadow sampling, bias, filtering, cascades
- `shaders/opengl/include/ambient.glsl`, `probes.glsl`, `irradiance_volume.glsl`, `lightmap.glsl` - the ambient and the bake
- `src/backend/opengl/frame/light/` - `GLShadowPlan`, `GLSunLayerCache`
- `src/backend/opengl/storage/light/` - `GLShadowAtlas`, `GLLightmaps`, `GLAtmosphere`
- `src/backend/opengl/offline/` - `GLSky`, `GLIBLBaker`, `GLIrradianceBaker`, `GLProbeBaker`, `GLSceneCapture`, `GLCaptureShadow`, `GLLampCubes`, `GLLightmapBaker`, `GLFixedWorld`, `ShadedRegion`
- `src/engine/system/sky/` - `SkySystem`, `Atmosphere`
- `src/engine/system/render/render_limits.h` - `MAX_LIGHTS` and `MAX_DECALS`, the limits a game may count on
