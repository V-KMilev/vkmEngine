# Animation

Animation moves things by a recorded movement: a lift that goes up and down, or a person who walks. You record the movement as keyframes in the editor, or import it with a character. Read this page before you make something move on its own, or before you change how characters are posed.

## The ideas

- **A keyframe** says where a thing is at one moment. A **track** is a list of keyframes, and the engine fills in what lies between them.
- **An `Animation`** is a component that moves its own entity along tracks, for doors, lifts and props.
- **A rig** is the skeleton of a character: bones, each hanging from another. The skin of the character follows the bones. A rig is an asset, not a set of entities.
- **A clip** is a recorded movement of a whole rig, such as a walk. It is an asset too, and an import brings it in with the model.
- **An `Animator`** is the component that plays clips on a rig. A character has one.
- **A fade** goes from one clip to the next over a moment, so a character does not jump from a run into a walk.
- **A marker** is a named moment in a clip, such as a footstep. When the clip passes it, your code hears of it.
- **A socket** holds a thing to a bone: a sword in a hand, a hat on a head.

## How a character is posed

A clip runs on the simulation's time, so it stops when the game is paused. On each tick, the engine moves every playing clip on and works out where each bone of each rig is. It blends in the clip that fades out, and then applies what your code asks of single bones, such as a head that looks at something.

The result is a pose. The physics puts a character's hitboxes on it, sockets place what the character holds, and the renderer draws the skin around it. When a ragdoll is active, it goes the other way: the physics moves the bodies, and the pose follows them.

A frame usually falls between two ticks. The engine poses each playing rig once more for that moment, so movement looks smooth at any frame rate.

## What it talks to

- **[script](script.md)** chooses the clips. A behavior plays a clip, or lets the character's speed pick one, and hears the markers.
- **[physics](physics.md)** runs after it in a tick. A platform that an animation moves pushes and carries what it meets, and a ragdoll takes a character over.
- **[resource](resource.md)** holds the rigs and the clips, and [pipeline](pipeline.md) makes them from a model file.
- **[render](render.md)** draws each character in its pose.
- **[audio](audio.md)** plays a character's steps at its clips' `footstep` markers.

## Go deeper

| To | Read |
|---|---|
| Move a prop, play and fade clips, hear markers, put a thing in a hand | [Animation in a game](animation/using.md) |
| Change how a pose is made, or how the skin is drawn from it | [Inside animation](animation/inside.md) |
| See every field of the components | [Components](reference/components.md#animation) |
| Turn a character into a doll that falls | [Ragdolls](physics/using.md#ragdolls) |
| Bring a character from a model file into a game | [Add a character](recipes/add-a-character.md) |

## Where the code is

- `src/engine/system/animation/` holds the systems: `animation_system.h` moves entities along tracks, `skeletal_animation_system.h` poses the rigs, and `bone_socket_system.h` places what a bone holds. Its folder `pose` builds the pose of one rig.
- `src/engine/ecs/component/animation/` holds the components.
- `src/engine/resource/asset/` holds the assets: `skeleton_asset.h` and `animation_clip_asset.h`.
