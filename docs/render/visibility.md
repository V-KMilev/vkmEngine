# What a frame draws

How each frame finds its camera, what it lists for the renderer, and which meshes it leaves out. Read it when you work on the engine, or when you wonder why a mesh is drawn or is not.

`VisibilitySystem` does this work, in the Visibility stage, after everything has its place for the frame. It finds the view, works out where every mesh stands and how big it is, and culls them: it leaves out those that the camera cannot see. Its result is `FrameProducts::visibility`. The `RenderView` is built from it ([Inside the renderer](inside.md)), and the editor finds what you click with it.

What a `Mesh` promises to a game is in [Rendering in a game](using.md#what-a-mesh-promises): fixed meshes, levels of detail, occlusion culling.

## The view

**In a game, the view is the scene's active camera.** One `ActiveCamera` keeps it (`FrameContext::camera`). The commands, the behaviors and the ear ask the same one, so all of them look through the camera that the frame does.

**A program that edits the scene can give its own,** before the Visibility stage: `FrameProducts::hostView`. The editor's `CameraControllerSystem` does. It is a free view, or a camera of the scene when `through` names one. It is cleared as each frame begins, so it is given anew in every frame.

### Under the loading cover

The loading screen hides the world while it is being made. A frame under it finds a view and culls only when the backend needs the world for its work (`RenderReadiness::readsWorld`): to send its objects to the graphics card, to place them in the lightmaps, to draw each of its materials and meshes once, or to bake it. It never does while another world is on its way in to replace this one.

Any other frame under it publishes no camera and empty lists (`VisibilitySystem::isRead`). It uses its time to make room for the objects that will come ([work ahead of need](../core/work-ahead-of-need.md)), so the first frame that reads the world does not have to (`VisibilitySystem::reserveColumns`).

## What it produces

`Visibility` (`src/engine/core/frame/visibility.h`) holds the frame's `RenderObjects` (`src/engine/core/frame/render_objects.h`). An object is one thing to draw: a mesh, a chunk of a terrain or a plant. The frame holds one column for each fact about the objects, such as their matrices, and lists that name an object by its index in the columns.

**A column** is a `PagedArray`. It grows a page at a time and never moves what it holds. It has the plants of the terrains first, then the terrains' chunks, and then the meshes, from `Visibility::meshFirst` on.

**The lists** are seven:

- **`visible`** is what the camera sees, in the order of the indices.
- **`scene`** is every object that is drawn, but for those that only the eye sees. The camera does not cull it: a shadow needs what stands outside the view but inside the light's, and a capture sees behind the camera. It has three parts: the fixed objects that cast shadows, the others that cast one, and those that cast none (`fixedCasterCount`, `casterCount`).
- **`swaying`** is the fixed objects of `scene` that cast a shadow and that the wind bends in this frame ([weather](../weather/using.md#the-wind)). It is empty in still air, as `RenderObjects::windy` says. They stay in the first part of `scene` too, where a bake finds them as in still air.
- **`viewmodels`** is those of `visible` that are parts of a viewmodel.
- **`viewmodelCasters`** is what casts a shadow on them under the sun and is not fixed. First come the casters among a viewmodel's own parts, in view or not. They cast on nothing else, so `scene` has none of them. Then come the others of `scene` that cast and are not fixed, without the body that the eye does not see (`SeenBy::AllButEye`), and `swaying`. It is empty while `viewmodels` is.
- **`changed`** is the objects whose columns differ from the last frame's, or that are gone or cast otherwise. With `allChanged`, every object may differ.
- **`remade`** is those of `changed` that differ in more than their place, their pose and their color, and every fixed one among them. An object that only moves is not in it, and neither is one that flashes red.

### What the backend keeps

The backend keeps two things of every object from frame to frame, and updates each from these lists:

- The copies of the columns on the graphics card follow `changed`.
- The places in the lightmaps follow `remade`.

So a crowd that moves costs the places nothing. Each of the two is a `GLHeldObjects`. An object gone from the end is in no list, so the count cuts it off. When the backend missed a frame (`RenderObjects::followsOn`), every object is written again.

### When an index moves

An index is an object's place in this frame and no more. What names an object from frame to frame is its entry in `keys`.

- **A mesh's index** moves as meshes come and go.
- **A chunk's index** moves when the space for the plants is made, grows or is given back, or when the chunks of another terrain come or go.
- **A plant's index** moves only when its group's place among the plants does ([terrain](../terrain/inside.md#in-the-cull)).

The meshes begin past the most that the plants and the chunks have taken in this world. So a terrain that is hidden or gone moves no mesh, and a fixed mesh stays cached. The indices that are left free list nothing.

Only a terrain that takes more than that moves the meshes: one that arrives, or one whose plants outgrow their space. Every mesh is then worked out again in that frame. The loading screen hides this for the terrains that a world arrives with. A terrain that is made while you play or edit costs one slower frame, and one more each time that its plants outgrow their space.

`fixedSerial` moves on in any frame in which a fixed object changes in more than its levels of detail. While it stays the same, the fixed objects stand where they did, with the meshes, materials and colors that they were given. So the shadow maps and the bakes do not work out their fixed casters again ([Inside the lighting](lighting-inside.md)). In a frame that moves it on and that follows the last one taken, the bakes look only at the objects in `remade`.

A fixed object that only draws another level of detail is in `remade` and does not move `fixedSerial`. The tiles of lamps and spots that drew the old level follow it. The sun's layers and the bakes do not: they draw levels of their own.

## The cull

Every mesh is worked out in parallel (`visibility_system.cpp`). Then one thread builds the lists, in the order of the objects. The chunks and the plants of a terrain have [rules of their own](../terrain/inside.md#in-the-cull). These are the rules of a mesh:

- **A mesh is in no list** when it lacks a mesh asset, a material or a `Transform`, when it has no size, or when the frame hides it ([`HiddenSet`](../ecs/hierarchy.md#hiding)). A hidden terrain lists no chunk and no plant.
- **A mesh is visible** when its box is in the camera's view (`Math::frustumIntersectsAABB`) and is not too small on the screen (`Culling::sizeOverCull`). `Camera::zFar` is how far anything is drawn.
- **A mesh casts a shadow** when `Mesh::castShadows` is set. Water with waves never does, and neither does one with `SeenBy::EyeOnly`. A viewmodel casts on itself alone.
- **`Mesh::seenBy` counts only through a camera of the scene.** The editor's free view sees every mesh. A viewmodel, the weapon in the player's own hands, is culled against the view of its own projection.
- **The box of a mesh** is its posed one when it is skinned ([Posed bounds](#posed-bounds)). It is larger for water with waves, by as far as they move it, and for what sways, by as far as the hardest wind bends it (`Wind::roomToSway`).

**Level of detail.** A level is picked for every mesh and not only for the visible ones, because the shadow pass draws the same level. It is published as `ObjectDraw::mesh`, so the renderer never reads `MeshAsset::levels`. A level starts at its own `MeshAsset::drawnFrom`, times the scale of the object. The levels a fixed object picks among are published too, a terrain's chunks and plants as well (`RenderObjects::levels`): what is kept from frame to frame, as the sun's layers, picks its own level by them (`RenderObjects::meshAt`). Other levels for it are a change, as another level drawn is.

**What fades.** A mesh fades out as it nears the size at which it is culled, within `Culling::FADE_BAND` above it. A terrain's plant fades out the same way, as it nears its layer's reach (`TerrainFoliage::maxDistance`). Past the end of a level's range, the next level fades in, on the samples of a pixel that the last one gives up. All of these are in `RenderObjects::fades`, and only the eye draws them ([fades](inside.md#fades)). Shadows change level at the end of the band, so a shadow that is kept is not drawn again across it. A capture draws the mesh that the entity was given, whatever level the eye picks (`MeshOf::Base`).

**Fixed meshes** (`Mesh::movable` off) are worked out once and cached, with `ObjectDraw::fixed` set:

- In each frame, one in `VisibilitySystem::FIXED_CHECK_STRIDE` is worked out again and compared. One that differs is a warning, and everything is worked out again.
- One that is hidden, shown or given another mesh is worked out in that frame, alone, and is the same warning. It changes the fixed world (`RenderObjects::fixedSerial`), so what was baked for that world is baked again.
- What is cached is also worked out again when what it was made from changes (`VisibilitySystem::ObjectSources`).
- A program that may edit the world (`HostChrome::authoring`) caches nothing.

**Occlusion** is not this system's work. With `RenderSettings::occlusionCulling` on, the backend also skips what is hidden behind other things (`GLOcclusionCull`). It tests each object by the box that this cull wrote.

## Posed bounds

A skinned mesh's stored bounds are those of its bind pose, the pose it was modeled in, and a character that moves leaves that box. Every cull trusts the box, so one that is too small would make a character vanish when it raises an arm.

So a skinned mesh that was posed in this frame gets the box around the origins of its posed bones, made wider by `MeshAsset::skinRadius` times the largest scale of a bone. Whoever fills a mesh's `skin` must also set its `skinRadius`.

## Key files

- `src/engine/system/visibility/visibility_system.h` - `VisibilitySystem`
- `src/engine/core/frame/visibility.h` - `Visibility`
- `src/engine/core/frame/render_objects.h` - `RenderObjects`
- `src/backend/opengl/storage/gl_held_objects.h` - `GLHeldObjects`
- `src/engine/core/frame/host_view.h` - `HostView`
- `src/engine/system/visibility/culling.h` - the culling constants and tests
- `src/engine/resource/asset/mesh_asset.h` - `MeshAsset`, with its levels of detail
