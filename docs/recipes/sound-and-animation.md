# Sound and animation

How to play a sound, start an animation, and make a character walk and run as it moves. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Play a sound

Give the behavior an `AssetRef<AudioClipAsset>` field, such as `thud`, and set it in the editor. Then play it from this entity, or from a place in the world:

```cpp
playSound(thud);
playSoundAt(thud, hit.point);
```

`playSound(step, 1.0f, 0.1f)` plays it a little different each time, by up to a tenth in pitch and volume. Use that for a sound that comes often.

## Play sounds and music that go on

Add an `AudioSource` to an entity and let it play on start, with no code. [Audio in a game](../audio/using.md) has loops, music, and what walls do to a sound.

## Play an animation

`playAnimation(runClip);` fades to the clip, on the nearest `Animator` on this entity or below it. A jump that should hold its last pose until the character lands says so:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
        playAnimation(jumpClip, DEFAULT_FADE, AnimationEnd::Hold);
```

## Stand, walk and run

List the three clips in the `Animator`, under **Speed Clips**, each with the speed it starts from. Then one line in the tick picks between them:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
        playBySpeed(controller->measuredSpeed);
```

## Hear a footstep

Write markers for the walking clip ([Markers](../animation/using.md#markers)), and listen for them in `onStart`:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    subscribe([this, rig](const AnimationEvent& event) {
        if (event.entity == rig && event.marker == "footstep") playSound(footstep, STEP_VOLUME, STEP_SPREAD);
    });
```

`rig` is the entity with the `Animator`: `findPartWith<Animator>()`.
