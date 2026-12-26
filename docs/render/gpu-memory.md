# What the graphics card holds

This page says how the backend keeps the world's assets on the graphics card: where the meshes, the textures and the materials live, and how they go up without making a frame late. Read it before you change how an asset is sent to the graphics card or kept there.

How the frame runs is in [Inside the renderer](inside.md). How an asset says that it changed is in [Inside resource](../resource/inside.md#versions-and-revisions).

## Uploads

`GLAssetMirror` mirrors the meshes, materials, textures and font atlases that the asset graph holds. It sends an asset up again only when the asset's version moves.

- **What the frame draws goes up at once**, whatever it costs. A decal's maps do not, as the decal waits until the decal arrays hold them.
- **The rest goes up ahead of need**, in the order it changed, as much a frame as the budget allows, before the frame's draws (the `Render/Uploads` job, [Work ahead of need](../core/work-ahead-of-need.md)). So no frame uploads a whole world, and no later frame pays for an object that it first turns to.
- **A large asset goes up in pieces.** A mesh or a texture of more than a band (`BAND_BYTES`) goes up a piece at a time, beside the copy that is drawn. It is drawn as it was until its last piece is up. One that finds no room makes its page first, as a piece of the same job. A font's atlas goes up whole, as a project has few.

An asset that changes again while it waits keeps its place in the queue. One that changed while its pieces came goes up whole when its turn comes, in one piece, as its pieces might never all be of one version. Once up, it goes to the back of the queue when it changes next. So something that a game writes in every frame, out of view, is shown whole a few turns of the queue late, and holds back nothing.

The loading screen waits for what had entered the queue by one moment (`GLAssetMirror::leftUpTo`), not for the queue to be empty. The walk of the graph runs again when an asset is added, committed or removed, so a terrain's chunks go up as they are made. The backend says whether a mesh or a texture is up at its version (`AssetUploads::isUploaded`). A texture's pixels are freed after that, and a terrain is shown once its own meshes and weight map are up, whatever else the world owes.

A copy goes once the graph no longer holds its asset.

## Meshes

Every mesh lives in one pool (`GLMeshPool`), in pages. A page is an index buffer and a vertex buffer of one layout, with a vertex array over them. Each `GLMesh` is a range of a page, so a run of meshes of one page is one `glMultiDrawElementsIndirect`.

- **Pages are made ahead.** The pool is made with a page of each layout. A layout whose meshes fill its pages past `FILL_MARK` has its next page made by the `Render/Uploads` job, before its next upload. The new page is as big as the layout's pages together, up to `PAGE_BYTES`, or as big as a mesh that is larger. So few pages are made, no mesh moves, and no upload ahead of need waits for room. A mesh that the frame draws and that finds no room makes its page at once.
- **A removed range is free again `RETIRE_FRAMES` frames later**, when the GPU is done with the frames that drew it. So neither a write over it nor a page's deletion makes the driver wait. A mesh sent up again whole takes another range, of its page or of another page of its layout. A page that then holds no mesh goes, unless its layout's meshes would fill the rest past `FILL_MARK` without it. So what a removal lets go of is not made again. With a layout's last mesh go all its pages.
- **A mesh goes up from the CPU** into its page, a band (`BAND_BYTES`) at a time, unlike a texture. A driver moves a page that the GPU copies into from video memory to host memory at its first draw, but leaves a page that the CPU writes where it is.
- **A new page is written at once.** A driver lays out a page's buffers at their first write, at a cost that grows with the page. So a new page has a word written at the start of each buffer, and its making pays that cost, not a later upload.

Skin data and lightmap coordinates ride in streams of their own ([Inside animation](../animation/inside.md)).

## Textures

Every texture asset is a layer of a page (`GLTexturePages`). A page is an array texture of the textures that read alike: one format, size, chain, wrap and filter. A driver charges a frame for each distinct texture that its draws bind. So a world that would bind a texture for each object binds a few pages instead.

A material's block names the layer of each of its maps (`MaterialUBO::mapLayers`, read through `mapAt()` in `shaders/opengl/include/material.glsl`). The block is written again when the material is bound after a map has moved. Every program that reads a texture asset samples a `sampler2DArray` at the layer it is given.

- **Behind the loading screen a page is made for the textures that wait for it**, a layer each (`GLAssetMirror::layersFor`), up to `GLTexturePages::mostLayers`. So a page that is made there has no empty layers. A page of the last world that a shared texture keeps alive stays as large as it was. For this the job makes no page before the last of the world's files has been read, and what stands behind such a texture in the queue waits with it. Once the arrival's stage `Loads` is over it waits for no file, so a game that keeps asking for textures never holds the screen up.
- **In play a new page holds as many layers as its kind's pages hold together**, or as many as wait, where that is more. So textures that come one by one share few pages, and no layer is ever copied.
- **No page is made before a texture needs it**, as making one costs a frame next to nothing.
- **A freed texture gives its layer back `RETIRE_FRAMES` frames later**, as a mesh gives back its range, and the next texture of its kind takes it then. A page that then holds none goes. A texture made again in another kind moves to that kind's pages.

**Only the GPU writes a page.** A driver lays a texture out again, whole, when writes from the CPU and from the GPU take turns in it, and the first time that it is drawn into or that blocks from a buffer go into it. That costs time for every byte of the page, unless the page holds nothing yet and the GPU does the first work with it alone. So a page is drawn into when it is made, or, for a block-compressed kind, has the smallest level of one layer copied to another. An upload goes through a stream of the pages' own, from which the GPU fills the layer. The stream is made with the pages. A region of it holds `REGION_BANDS` bands of `BAND_BYTES`, and an upload fills a layer a band at a time.

The stream turns at the end of every frame. Only a frame that wrote to it places a fence there, as a fence ends a batch of commands, which the driver charges the frame for. What goes up ahead of need writes no more in a frame than a region holds, so it waits only for copies asked for frames before. What goes up at once turns the stream early where it must, and waits for the GPU region by region. So the stream stays a few bands long, whatever the size of an upload.

**A chain built at upload** is drawn a level at a time, a band of its rows a piece. Each texel is the mean of the area under it in the level above, in linear light (`shaders/opengl/offline/page_level`). The driver's `glGenerateMipmap` is not used, as it would build the chain of every layer of the page.

## Materials

A material's block lies in a page of blocks, `MATERIALS_PER_PAGE` to a page. The next page is made ahead, as a mesh layout's is. A block is written through a stream of the mirror's own, in the same way as a texture.

## Room for what grows

The pools' pages, the objects' columns (`Render/Columns`) and the frame's ring have room made before it is needed. What grows with a world's content in play is made by the job that uses it, one large target a piece:

- a layered material's arrays (`GLLayerMaps`), made beside the ones drawn and put in their place once every layer is in;
- the decal arrays (`GLAssetMirror::decalMaps()`), a layer for each material the frame's decals lay, made again in the same way at twice the layers once those materials outgrow them;
- the probes' arrays (`GLProbeArray::step`);
- an irradiance volume's targets (`GLIrradianceBaker::make`);
- the cubes of the lamps that cast in a capture (`GLLampCubes`), each of which is then drawn as a piece of its own;
- a lightmap bake's pages and maps.

What these replace is freed a texture a frame ([What is let go](#what-is-let-go)). Three things are made where they are needed: the sun's map of a capture, with a capture that has casters; a sky bake's cubes, with the first step of a bake that finds none; and the probes' capture, as a probe's bake begins (`GLProbeArray::ensureCapture`). Making them costs no more than the piece beside them. The decal cells (`GLDecalBins`) are made in the first frame that bins decals, and again in a frame that draws more decals than they are laid out for, at twice as many, so once each time the most decals a frame has drawn doubles. They hold eight cells a decal, up to what the least storage block holds (`GLDecalBins::mostCells`), whatever the decals' spread.

A layered material whose layer's map changes size is drawn with its old arrays, whole, until the new ones are in. One shown for the first time in play draws with its layers' factors alone until its arrays are in, a few pieces later. Arrays of a few neutral texels stand in for them (`GLAssetMirror::neutralMaps()`).

## What is let go

A driver moves what the GPU drew with and then left idle out of video memory and into host memory, every few minutes, and the frame it does that in waits in its swap. A texture's move costs far more than its bytes: a few idle targets make a frame of a hundred milliseconds or more. What is drawn with again moves back, at a cost of its own. So the backend lets go of what nothing draws with:

- **A feature's targets exist only while it is on**: the ambient occlusion's (`GLGTAOPass`), the reflections' (`GLReflectionPass`), the upscale's (`GLUpscalePass`), the bloom's chain, and the scene's multisampled twin and reflection inputs (`GLBackend::sizeTargets`). A pass lets go of them in the first frame it is off and makes them in the first it is on, so their cost falls at a change of the settings.
- **A scene's feature exists only in a scene with it**: the fog's volume (`GLFogVolume`), the water's ripples, swell and shore (`GLWater`), and the decals' layers (`GLDecalLayers`), 20 bytes a pixel of the scene, and cells (`GLDecalBins`), whether a decal is in sight or not.
- **A scene's feature exists only in a scene with it**: the volume of what the weather has in the air (`GLFogVolume`), 8 MiB, the water's ripples, swell and shore (`GLWater`), the clouds' noise and domes (`GLClouds`), 57 MiB, or 21 where the scene is drawn less than 1024 pixels high, the reflections of wet ground (`GLReflectionPass`), 4 bytes a pixel of the scene, the deep snow (`GLSnow`), 9 MiB, the map of what it lies on (`GLSnowGround`), 20 MiB, which wet ground needs too, and that of the tracks in it (`GLSnowTracks`), 18, or 27 with a figure near, the map of what the rain falls on (`GLShadowAtlas::releaseOpenSky`), 16 MiB, and as much again once something has moved there, the weather's own map of what keeps the rain and the snow off (`GLWeatherPass`), 4.5 MiB, and the decals' layers (`GLDecalLayers`), 20 bytes a pixel of the scene, and cells (`GLDecalBins`), whether a decal is in sight or not.
- **Two things made for decals stay in a scene without them**, for the next one laid: their records (`GLDecalBins`), 80 bytes for each decal as the view last took them, so a frame copies only those that changed, and the decal arrays (`GLAssetMirror::decalMaps`), a texture page each at the most.
- **A bake's targets go once it is done**: the lightmap bake's targets with its last piece, a sky bake's second set of cubes once the light shows the new one and no bake follows it (`GLIBL::releaseBack`) and both sets once a scene asks for no sky (`GLIBL::release`), and the captures' blocks and shadow maps (`GLSceneCapture::release`, `GLCaptureShadow::release`), the probes' capture (`GLProbeArray::releaseCapture`) and the lightmap bake's places once every bake rests (`GLBackend::bakesRest`). Behind the loading screen these last go as the world's captures end, as a light rests only after a second of play. A bake in play makes them again as it begins.
- **The stand-ins' world goes after its round** (`GLStandIns::drawn`), and the next round makes it again.
- **The sun's shadow layers go as a world comes up without a sun or without anything fixed** (`GLShadowAtlas::releaseSunLayers`), behind its loading screen, and are made again once a sun shines on something fixed. At the default `shadowResolution` of 4096 they take 256 MiB, so they stay from one sunny world to the next. A sun that sets lets go of nothing, as it rises again.
- **The other shadow maps stay for the run** (`GLShadowAtlas`): the atlas of what moves, 96 MiB at that resolution, and the point lights' cubes, 48. Half the resolution takes a quarter of the layers and of the atlas.

**A texture out of use goes to the backend's one list of them** (`GLSpentTextures`), as its deletion may hold the driver for a frame, and longer while frames in flight still read it. The `Render/Spent` job frees the oldest once no frame in flight reads it, and one a frame at the most. The list takes what the bakes, the sky, the probes and the lightmaps let go of, the arrays that larger ones replace, and what a pass no longer needs in the scene (`GLFrameContext::spent`). Some textures do not go to the list and are deleted at once, such as the targets that a change of the settings or of the window's size replaces, those of an irradiance volume that the scene no longer has, the texture pages that a change of level leaves empty, all in one frame, and the stand-ins' world. Behind the loading screen the Captures stage waits for all that was let go of by the captures' end, so a world's first frames free none of it. The lightmaps of the world before wait for play instead (`GLLightmaps::beginFrame`). They are large, and freeing a large texture while a world's assets go up holds the driver for most of a frame, whether the GPU is done with it or not. In play it hardly does.

What has to stay, though a frame may not draw with it, is kept in use: room made ahead, textures out of view, the relight's surfels, the loading picture, the targets of the effects that come and go. After each frame's passes, `GLBackend::endFrame` gives a `Vkm::OpenGL::InUseRing` the frame's time, and the ring copies a little from every living texture and buffer in turn. So the driver finds none of them unused.

## When the card is full

A driver first moves what it holds to the computer's own memory, which makes the frames slow. Once that is full too, what a call would have made has nothing behind it, and what draws with it is missing or black. The backend asks the driver for that once a world, as its last stage closes (`GLBackend::advance`), and says so in the log, in a shipped game too. What play makes after that is asked for when the next world comes up. The frame's ring stops the program instead, as a frame has nowhere else to write ([Room for what grows](#room-for-what-grows)).

## Key files

- `src/backend/opengl/asset/gl_asset_mirror.h` - `GLAssetMirror`, the copies of the assets
- `src/backend/opengl/asset/gl_mesh_pool.h` - `GLMeshPool`
- `src/backend/opengl/asset/gl_texture_pages.h` - `GLTexturePages`
- `src/backend/opengl/asset/gl_layer_maps.h` - `GLLayerMaps`, a layered material's arrays and the decal arrays
- `src/backend/opengl/asset/gl_spent_textures.h` - `GLSpentTextures`, the textures out of use
- `src/backend/opengl/storage/gl_decal_bins.h` - `GLDecalBins`, the view's decals as the box draw and the forward programs read them
- `src/backend/opengl/storage/gl_decal_layers.h` - `GLDecalLayers`, what the decal boxes laid on the prepass's surfaces
- `src/backend/opengl/asset/gl_upload_sizes.h` - `BAND_BYTES`, `REGION_BANDS`, `FILL_MARK`, `PAGE_BYTES`, `RETIRE_FRAMES`
