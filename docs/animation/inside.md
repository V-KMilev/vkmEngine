# Inside animation

This page is for anyone who changes how a character is posed or how its skin is drawn. It follows a pose from the clip to the screen: how the bones are placed, when a pose is made again between two ticks, and how the graphics card gets it. Read [Animation in a game](using.md) first.

## How a rig is posed

`SkeletalAnimationSystem` poses every rig and publishes the result as a `PoseBuffer` on `FrameProducts::poses`. Each rig has one slice of it:

- **The pose**: the transform of each bone in the rig's model space. Sockets and physics read it.
- **The palette** beside it: the same transforms in the form the vertex shader wants.
- **Bounds**: a box around the origins of the bones. The skin reaches further out, so the culls widen the box ([posed bounds](../render/visibility.md#posed-bounds)).

`composePose` makes one pose in one loop over the bones. It starts from the bind pose and puts the clip over it, then blends in the clip that fades out, or the pose held from a fade that another clip cut short, then the overlays ([laying a pose over the clips](using.md#laying-a-pose-over-the-clips)), and then applies the adjustments. Then it places the bone under its parent: `global[i] = global[parent] * local`. This works only because a parent always has a lower index than its children ([resources](../resource/inside.md)).

A fade blends the position, the rotation and the scale of each bone under its parent. Blending finished matrices instead would pull a joint toward the point between two positions, and the limb would get shorter.

Overlays are blended with each other first, and the result is blended over the pose. So while one takes over from another, the clip under them never shows through.

**When a rig is posed.** A tick poses each rig, in parallel once there are enough rigs to make it worth it. A frame that is drawn between two ticks poses a playing rig again for its moment, as it does with a moving body ([physics](../physics/inside.md#drawn-between-ticks)). While a ragdoll is active, the rig's pose is made from the ragdoll's bodies, and its clip stands still. Every rig is also posed again in each frame while time stands still (`Clock::isStopped`), in the editor while the game does not play and in a game behind a menu that pauses it. So an `Animator` whose time is moved by hand shows that pose, and one that a behavior adjusts as it starts under the main menu shows that too. And every rig is posed in the first frame after the world is replaced, because a new world uses the same entity slots.

**The space a pose is in.** Skinned vertices are placed in the rig's model space, and the world matrix of the rig's entity then places the character. So an import puts the `Animator` on the entity that the bones belong to, and each skinned mesh under it without an offset. The system logs a skinned mesh whose skeleton is not its rig's, and one that stands away from the rig's origin.

## The GPU path

Which bones move a vertex, and how much, is a second vertex stream in the skinned layout of `GLMeshPool`. It is not part of `Vertex`, or every mesh would pay for it, most of all in the shadow pass.

- **The palettes** of a frame go to the graphics card as one array (`RenderView::SceneLists::skinMatrices`). Each object says where its rig's part of it begins.
- **The batches** are sorted by whether a draw is skinned before anything else, so a pass changes to the skinned program once. Only see-through things are drawn from the farthest to the nearest instead.
- **A skinned program** is the static one built with `SKINNED`. All of them take the position from `instanceWorldPosition` (`shaders/opengl/include/instancing.glsl`), so the depth prepass, the forward pass and the shadows agree.
- **Captures**, such as a reflection probe's, leave skinned meshes out, as they do all that moves.

Two limits are there on purpose:

- **Normals are exact only while a bone is scaled the same on every axis.** Rigs almost never do anything else.
- **The shader does not check bone indices.** The importer leaves out an influence of a joint that the skin does not have. A mesh under a rig that is not its own is logged, instead of being checked at each vertex.

## Key files

[Animation](../animation.md#where-the-code-is) names the folders and the systems. Beside them:

- `src/engine/system/animation/playback.h` - where a clip's playback stands, and `crossesMarker`
- `src/engine/system/animation/pose/clip_pose.h` - `composePose`
- `src/engine/system/animation/pose/ragdoll_pose.h` - the pose of a ragdoll's bones
- `src/engine/system/animation/pose/scene_pose.h` - a whole scene as it stands before Play, without the systems (`poseAtRest`), for the editor's pictures of prefabs
- `src/engine/core/frame/pose_buffer.h` - `PoseBuffer`
- `src/pipeline/import/model/model_import.cpp` - a clip's markers from its `.import` (`buildClip`)
- `src/backend/opengl/frame/gl_skin_palette.h` - the frame's palettes
