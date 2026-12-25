# Sound and animation

How to play a sound, start an animation, and make a character walk and run as it moves. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Play a sound

Give the behavior an `AssetRef<AudioClipAsset>` field, such as `thud`, and set it in the editor. Then play it from this entity, from a place in the world, or flat, the same wherever the player is:

```cpp
playSound(thud);
playSoundAt(thud, hit.point);
subscribe([this](const UIClickEvent&) { playFlatSound(click); });   // in onStart
```

`playSound(thud, 1.0f, 0.1f)` varies its pitch and volume by up to a tenth each time, for a sound heard often.

## Play sounds and music that go on

Add an `AudioSource` to an entity and let it play on start, with no code. [Audio in a game](../audio/using.md) has loops, music, and what walls do to a sound.

## Play an animation

`playAnimation(runClip);` fades to the clip, on the nearest `Animator` on this entity or below it. It also takes the fade in seconds, what the clip does at its end, and the seconds it lasts. The lamplighter's lift:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
            playAnimation(reachClip, liftTime * 0.5f, AnimationEnd::Hold);
```

## Stand, walk and run

In the `Animator`'s **Speed Clips**, give each clip the speed it starts from, a walk or a run the speed it was made at (**Natural Speed**), and a crouched or prone one its **Stance**. Paintball poses a player so:

<!-- snippet: ../../examples/paintball/src/runner.cpp -->
```cpp
    if (struck)              playAnimation(putOut, fade, AnimationEnd::Hold);
    else if (out)            playAnimation(handUp, fade);
    else if (walk.sliding()) playAnimation(slide, fade, AnimationEnd::Hold);
    else if (walk.airborne)  playAnimation(fall, fade);
    else                     playBySpeed(walk.measuredSpeed, walk.stance, fade);
```

## Hold something while it moves

Make a clip whose first frame has the arms round it, with keys only for the arms, and [lay it over](../animation/using.md#laying-a-pose-over-the-clips) whatever plays. Paintball's marker, down while a player is prone or out:

<!-- snippet: ../../examples/paintball/src/runner.cpp -->
```cpp
    overlayPose(bare ? AnimationClipHandle{} : AnimationClipHandle{hold}, fade);
```

## Hear a footstep

1. Put a marker named `footstep` in the walking clips where each foot comes down ([Markers](../animation/using.md#markers)).
2. Add a **Ground Sound** to what it walks on, with a clip for a step and one for a landing. One on a parent speaks for the bodies below it, and a **Terrain** has one for each painted layer.
3. Add **Footsteps** to the character. [Footsteps](../audio/using.md#footsteps) also says how to hear them in code instead.
