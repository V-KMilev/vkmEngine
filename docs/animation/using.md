# Animation in a game

This page is for anyone who makes things in a game move by themselves. It has two halves: moving a prop along keyframes, and playing clips on a character. The second also says how to fade between clips, choose one by speed, hold something, hear a footstep and put a thing in a hand.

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

`setKeyframe` replaces the key at exactly that time, as the editor's Set Key does at a key the playhead stands on, and adds one at any other time. A track without keyframes leaves its part of the `Transform` alone. The easing curves are in `Math::Easing` (`base/math/easing.h`). Every `Animation` moves on every tick, whether anyone sees it or not. A frame that falls between two ticks draws the thing where it is by then, its size too, so it moves smoothly at any frame rate, with a `Rigidbody` or without.

**Longer in the editor.** The timeline of the Animation panel shows the whole animation, and at least a second. To make the animation longer, pull its last key past the end of the ruler, or set the Length on its card in the Inspector.

**A loop that ends in the pose it began with goes on at its speed**, so what rides a circling platform feels no seam. Give the last key the value of the first. Any other loop jumps back at its end: a cut on the tick, in which its body has no speed.

**It starts by itself.** With `playOnStart` on, it starts on the first tick, so nothing moves in the editor before Play. It starts only once, so one that does not loop stays at its end. To start it later, turn `playOnStart` off and set `playing` from a behavior. An `Animator` works the same way.

**In a game for several players** the server plays it, and the others see where the thing is. On a part of a prefab instance each computer plays it from its own start, so a platform that players ride stands in the scene itself ([what replicates](../net/using.md#what-replicates)). A prop whose loop jumps back needs a `Kinematic` `Rigidbody`, or the others see it slide back.

## Skeletal clips

A rig is a `SkeletonAsset` and a clip is an `AnimationClipAsset`. An import reads both from a model file ([importing](../pipeline/importing.md)). An `Animator` brings them together for one character. A scene saves its settings, but not where playback stands, a fade or the changes to single bones.

**One `Animator` for each character, on the entity of its rig.** An import gives each mesh of a character its own entity under the rig. A skinned mesh follows the nearest `Animator` at or above it, so the body, the clothes and the hair move together.

Light the Town's walker plays its clips by its speed (`examples/light_the_town/src/walker.cpp`).

### Fading from one clip to the next

```cpp
Animator::crossFadeTo(get<Animator>(character), runClip, 0.2f, AnimationEnd::Loop);
```

The old clip goes on playing while it fades out, so the feet do not freeze when a run fades into a walk. If you go back to the old clip during the fade, the fade turns round. Another clip during the fade fades from the pose as it shows, held still, so a character that goes from idle to walk to run within one fade never jumps. In a behavior, `playAnimation(clip)` does all this for the nearest `Animator` on its entity or below it.

A behavior can ask in every tick: a clip that plays goes on, and one with `AnimationEnd::Hold` stays on its last pose once it has run out. To play it again with no other clip in between, as for one shot after another, set the `Animator`'s `playing`. The `Animator`'s `ended` names a clip that has run out.

`playAnimationThen(hit, stand)` plays the first clip once, and as it runs out fades into the second, which repeats. Asked in every tick it goes on with the second, until another clip was asked for in between. So for a clip that each press of a key plays again, ask for the second one first: `playAnimation(stand); playAnimationThen(shoot, stand);`.

### Choosing a clip by speed

Fill the `Animator`'s `speedClips` with the clips from slowest to fastest, such as idle, walk and run. Each plays from its `fromSpeed` up to the next one's. The speed is in whatever unit the game uses: for a body on its feet, meters a second.

In a behavior, `playBySpeed(speed)` fades to the clip for the speed and loops it. So a walker needs one call in its tick, where `body` is its `CharacterController`:

```cpp
if (body->airborne) playAnimation(fallClip);
else                playBySpeed(body->measuredSpeed);
```

`airborne` is a jump or a real fall. A character that only steps off a curb leaves the ground too (`grounded`), and its fall clip would flicker.

A clip changes only when the speed is past the boundary by a share of it, `Animator::SPEED_BAND`. So a speed that stays near a boundary does not change the clip on every tick. `Animator::speedClipFor` makes the choice without playing anything.

**The feet keep pace.** A walk or a run was made at one speed, and played at another its feet slide. Give the clip that speed as its `naturalSpeed`, and `playBySpeed` plays it at the character's speed over it, its `pace`, on top of the `Animator`'s `speed`. A clip without one, such as an idle, plays at the `Animator`'s speed. Any other clip that starts plays at a pace of 1. A clip that has to last a set time, such as a reload as long as the weapon's, gets those seconds as the last argument of `playAnimation`, and its pace makes it fit, up to `MAX_PLAY_SPEED`. A clip fading out plays on at its own pace, not the one coming in.

**A stance has clips of its own.** Each speed clip has a `stance`, `Standing` unless you say otherwise. A character that crouches gets a second set, such as a crouched idle and a crouched walk, each with the stance `Crouched`, and one that lies prone a third, with the stance `Prone`. `playBySpeed` chooses only among the clips of the stance it is given:

```cpp
playBySpeed(body->measuredSpeed, body->stance);
```

Each stance's clips run from slowest to fastest, and the sets may stand in any order in the list. A stance with no clips plays nothing, so the clip that is playing goes on.

### Laying a pose over the clips

Make a clip whose first frame has the pose, such as the arms round a rifle, and keys only for the bones of that pose. `overlayPose` lays the frame over whatever clip plays. A character then needs one rifle clip, and not a rifle version of its idle, its walk and its run:

```cpp
overlayPose(rifleArms);   // on, or over from another
overlayPose({});          // off
```

Both fade, and asking again in every tick does nothing more. The overlay gives only the turns of the bones that its clip turns, and all the rest stays the playing clip's.

**What the overlay keeps still.** The topmost of its bones, such as the upper arms, keep their turn in the axes of the rig's entity, and those below them turn with them as the clip has it. So a rifle points the same way while a run leans and swings the spine. With keys on the spine as well, the spine is the topmost: the run no longer leans it either, and the arms stay on it as the clip has them.

### Moving a single bone

`Animator::adjust` is a list of `BoneAdjust`, each a turn, an offset or a scale for one bone, given in the axes of the rig's entity. The engine applies them after the clip and the overlay, and before it places the bones below. So when a behavior turns a head or aims an arm, the hand, what it holds and the skin all follow.

The list stays until you change it, so remove an entry that you no longer want. An entry's `weight` takes the bone part of the way, from the clip's pose at 0 to the whole change at 1, so an adjust eased in and out never snaps as a fade begins or ends.

`BoneAdjust::aimed` makes the adjust that points a bone along a direction, whatever the clip does with it. It takes the rig, the bone, the bone at its other end, and the direction. Light the Town's walker points its arm forward with the pole, and up at a lamp:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    animator->adjust = {
        BoneAdjust::aimed(*rig, upper, forearm, carryUpperArm),
        BoneAdjust::aimed(*rig, upper, forearm, liftedArm),
        BoneAdjust::aimed(*rig, forearm, hand, carryForearm),
        BoneAdjust::aimed(*rig, forearm, hand, liftedArm),
    };
```

Of two for the same bone, the later takes it from the earlier by its `weight`, so the walker lifts the arm by the weights of the second and the fourth.

## Markers

A marker is a named moment in a clip: a footstep, or the frame in which a swing lands. When the clip passes it, the engine sends an `AnimationEvent` (`system/animation/animation_events.h`) with the marker's name and the entity of the `Animator`. A behavior hears it with [`subscribe`](../script/using.md#your-first-behavior). A marker named `footstep` is heard as one, on a character with `Footsteps` ([Footsteps](../audio/using.md#footsteps)). Model files have no markers, so you write them in the settings beside the clip's file ([the files beside the art](../pipeline/importing.md#the-files-beside-the-art)):

```json
{ "clips": { "clip2": { "markers": [ { "name": "footstep", "time": 0.12 } ] } } }
```

- A marker is sent once each time playback passes it, forward or backward. One at the very start of a clip is sent as a loop comes round to it, not as the clip begins.
- Only the clip that is playing sends markers, not the one that fades out. So a fade never doubles a footstep.
- A paused game sends none. Setting `Animator::time` jumps there without sending any.

## Bone sockets

To put a weapon in a hand, give the weapon a `BoneSocket` with the name of the bone and an offset. `BoneSocketSystem` places it on that bone on every tick and in every frame.

- **Make it a direct child of the entity with the `Animator`**, not of a mesh below it.
- **Do not write its `Transform`.** The engine writes it again and again. Set the `offset` instead.
- **A bone is given by name**, not by index, because a bone that is added when the model is exported again moves every index.

A socket that cannot be placed stays where it was, and the engine logs the reason once.
