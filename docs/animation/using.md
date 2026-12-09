# Animation in a game

This page is for anyone who makes things in a game move by themselves. It has two halves: moving a prop along keyframes, and playing clips on a character. The second also says how to fade between clips, choose one by speed, hear a footstep and put a thing in a hand.

Keyframes move the `Transform` of an entity. Clips pose the bones of a rig and write no `Transform`, as a bone is a part of the rig and not an entity. Both move on the tick and not on the frame, because the physics reads what they make.

## Keyframe tracks

`Animation` has a `position`, a `rotation` and a `scale` track. Each track has an easing curve and its keyframes. The component also has a length, a speed and whether it loops:

```cpp
Animation bob;
bob.position.easing = Math::Easing::EaseInOutSine;
bob.position.addKeyframe(0.0f, {0, 0, 0});
bob.position.addKeyframe(2.0f, {0, 5, 0});
bob.position.addKeyframe(4.0f, {0, 0, 0});
```

`setKeyframe` replaces the key at exactly that time, as the editor's Set Key does at a key the playhead stands on, and adds one at any other time. A track without keyframes leaves its part of the `Transform` alone. The easing curves are in `Math::Easing` (`base/math/easing.h`). Every `Animation` moves on every tick, whether anyone sees it or not.

**It starts by itself.** With `playOnStart` on, it starts on the first tick, so nothing moves in the editor before Play. It starts only once, so one that does not loop stays at its end. To start it later, turn `playOnStart` off and set `playing` from a behavior. An `Animator` works the same way.

## Skeletal clips

A rig is a `SkeletonAsset` and a clip is an `AnimationClipAsset`. An import reads both from a model file ([importing](../pipeline/importing.md)). An `Animator` brings them together for one character. A scene saves its settings, but not where playback stands, a fade or the changes to single bones.

**One `Animator` for each character, on the entity of its rig.** An import gives each mesh of a character its own entity under the rig. A skinned mesh follows the nearest `Animator` at or above it, so the body, the clothes and the hair move together.

Light the Town's walker plays its clips by its speed, and its footsteps on their markers (`examples/light_the_town/src/walker.cpp`).

### Fading from one clip to the next

```cpp
Animator::crossFadeTo(scene().get<Animator>(character), runClip, 0.2f, AnimationEnd::Loop);
```

The old clip goes on playing while it fades out, so the feet do not freeze when a run fades into a walk. If you go back to the old clip during the fade, the fade turns round. In a behavior, `playAnimation(clip)` does all this for the nearest `Animator` on its entity or below it.

### Choosing a clip by speed

Fill the `Animator`'s `speedClips` with the clips from slowest to fastest, such as idle, walk and run. Each plays from its `fromSpeed` up to the next one's. The speed is in whatever unit the game uses: for a body on its feet, meters a second.

In a behavior, `playBySpeed(speed)` fades to the clip for the speed and loops it. So a walker needs one call in its tick, where `body` is its `CharacterController`:

```cpp
if (body->grounded) playBySpeed(body->measuredSpeed);
else                playAnimation(fallClip);
```

A clip changes only when the speed is past the boundary by a share of it, `Animator::SPEED_BAND`. So a speed that stays near a boundary does not change the clip on every tick. `Animator::clipForSpeed` makes the choice without playing anything.

### Moving a single bone

`Animator::adjust` is a list of `BoneAdjust`, each a turn, an offset or a scale for one bone, given in the axes of the rig's entity. The engine applies them after the clip and before it places the bones below. So when a behavior turns a head or aims an arm, the hand, what it holds and the skin all follow.

The list stays until you change it, so remove an entry that you no longer want.

## Markers

A marker is a named moment in a clip: a footstep, or the frame in which a swing lands. When the clip passes it, the engine sends an `AnimationEvent` with the marker's name and the entity of the `Animator`. [Hear a footstep](../recipes/sound-and-animation.md#hear-a-footstep) has the code that listens. Model files have no markers, so you write them in the settings beside the clip's file ([the files beside the art](../pipeline/importing.md#the-files-beside-the-art)):

```json
{ "clips": { "clip2": { "markers": [ { "name": "footstep", "time": 0.12 } ] } } }
```

- A marker is sent once each time playback passes it, forward or backward.
- Only the clip that is playing sends markers, not the one that fades out. So a fade never doubles a footstep.
- A paused game sends none. Setting `Animator::time` jumps there without sending any.

## Bone sockets

To put a weapon in a hand, give the weapon a `BoneSocket` with the name of the bone and an offset. `BoneSocketSystem` places it on that bone on every tick and in every frame.

- **Make it a direct child of the entity with the `Animator`**, not of a mesh below it.
- **Do not write its `Transform`.** The engine writes it again and again. Set the `offset` instead.
- **A bone is given by name**, not by index, because a bone that is added when the model is exported again moves every index.

A socket that cannot be placed stays where it was, and the engine logs the reason once.
