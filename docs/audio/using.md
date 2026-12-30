# Audio in a game

This page is for anyone who adds sound to a game. It says how to play a sound from a thing or from a place, how a character's footsteps are heard, and where the world is heard from. It also covers the player's volume, what a pause does, and how walls and rooms change a sound.

## A source

An `AudioSource` plays at most one sound at a time, and has no `play()` call. `playing` says what the source should do: write it to start or stop the sound, and read it to learn that a sound without `loop` has ended.

```cpp
get<AudioSource>().playing = true;                        // start

const AudioSource* door = tryGet<AudioSource>(m_door);
if (door && !door->playing) openTheDoor();                // it ended
```

- Setting `playing` on a source that plays already does nothing. A source that is given another clip while it plays starts that clip.
- Every stop fades out for a moment, so it never clicks. For a longer fade, let a behavior lower the `volume`.
- With `playOnStart` on, the source starts by itself once the world plays, also behind a pausing menu. So a scene that is open in the editor is quiet until Play, and a menu's music starts with its scene.
- A level played alone is heard from the moment that the player first sees it. What it starts behind the splash or the loading screen waits until then, so its first sound is heard whole.
- A hidden source is silent. Once it is shown, a sound that was `playing` starts from its beginning. One with `playOnStart` starts when it is first shown ([hiding](../ecs/hierarchy.md#hiding)).

## A sound with no entity

```cpp
playSoundAt(shot, position, 0.55f);
playFlatSound(click);
```

Use this for a sound that nothing goes on making, or one that comes again before the last has ended, such as shots. A flat one has no place and sounds the same wherever the ear is, for a menu's click or a countdown. Nothing can stop or move the sound later. When a client runs a tick again for the network, its sounds are not heard a second time.

These calls take a volume, and how much it and the pitch vary at random. For more, such as a bus, a priority or how far it carries, send the request yourself (`system/audio/audio_events.h`):

```cpp
PlaySoundEvent horn = PlaySoundEvent::at(shipHorn, position);
horn.params.maxDistance = 400.0f;
horn.bus = "Ambience";
events().emit(horn);
```

## Footsteps

A character's steps and landings need no code. Give the ground what it sounds like, and the character ears for it:

1. **On the ground, a `GroundSound`**: the clip of a step and of a landing. The bodies below it that have none of their own share it, so a pier of many planks needs one. A `Terrain` names one for each of its painted layers, in `groundSounds`.
2. **On the character, `Footsteps`**, beside its `CharacterController`: how loud, how loud crouched or prone, and how much each step varies.
3. **In the walking clips, a marker named `footstep`** where a foot comes down ([Markers](../animation/using.md#markers)).

`FootstepSystem` plays the ground under the feet at each marker, and as the character lands out of the air (`CharacterController::airborne`), so a step off a curb is no landing. Every end of a network game hears every character. A ground without a sound is silent, and so is a character without `Footsteps`.

**In snow,** steps and landings sound of snow, with recordings that come with the engine. That is where [snow](../weather/using.md#the-snow) covers at least half of the ground, and nothing with a collider stands over it. A ground without a sound stays silent there too. A scene that mutes its weather, with `AcousticsSettings::weather` at 0, hears the ground's own sounds.

**For your own rules,** leave `Footsteps` off and listen to what it listens to: `AnimationEvent` for a step and `LandingEvent` for a landing, with `groundSoundAt` (`ecs/component/audio/ground_sound.h`) for what is underfoot and `weatherAt` for the snow on it. A landing says how hard it was, so a behavior can also listen beside it, for a grunt, dust or a fall's damage:

```cpp
subscribe([this](const LandingEvent& landing) {
    if (landing.entity == entity() && landing.speed > hardLanding) playSound(grunt);
});
```

## Where it is heard from

A spatial source is at full volume up to `minDistance` and silent at `maxDistance`. Its `rolloff` says how it fades between the two. With `spatial` off it sounds the same everywhere, for music and menus.

A source that starts out of range still starts, because it may move closer. A one-shot out of range is dropped.

**Use mono clips for spatial sounds.** A mono clip moves from one side to the other as its source passes. The right channel of a stereo clip is never heard on the left, so the sound only leans to a side. The engine warns about such a clip and plays it as it is.

**The listener is a component of its own,** so a third-person game can hear from the character and look from the camera. Of several active listeners, the one with the lowest entity number is used. With none, the active camera hears, at the player's volume alone.

**Volumes are linear gains**: 0.5 is half the amplitude, which does not sound half as loud. A slider of your own must convert its position first. The player's volume, below, does that for you.

## The player's volume

How loud the whole game plays is the player's own choice (`PlayerSettings::volume`), 0 for silent and 1 for full. A slider with a [`UISetting`](../ui/using.md#settings) sets it.

- **The slider's middle sounds about half as loud,** in every game, because the engine turns the value into a gain by one curve, the square.
- **Each bus has a volume of its own under it.** The project names its buses, such as Music and Effects, on the Sound page of Project Settings (`soundBuses`). The `bus` of an `AudioSource` or a `PlaySoundEvent` names the one a sound plays on, read when it starts. A sound naming none plays on the project's `defaultSoundBus`, or under the master volume alone when there is none. A name the project does not list plays under the master volume alone, with a warning. A slider whose `UISetting` names the bus sets its volume. Every sound on the bus follows the change at once, one that plays already too.
- **The scene has a level of its own,** `AudioListener::volume`, and the two are multiplied. A negative level, or one that is not a number, is heard as silence.
- **A shipped game remembers the choice** ([the player's settings](../ui/using.md#settings)).

## Pause

When a game pauses, its sounds go on, so the music and the clicks of a menu are heard. A source with `playOnStart` starts behind the pause too.

The editor's Pause is something else: it holds every sound and lets it go on afterwards. Stop in the editor ends every sound. Neither ever happens in a shipped game.

## Acoustics

The static and kinematic colliders of the world shape what is heard. A sound behind a wall is quieter and duller. The room around the listener adds a reverb: none in the open, a long one in a hall.

- A scene can turn acoustics off, or scale the reverb, in its environment (`AcousticsSettings`).
- A spatial source can turn its own `acoustics` off, to be heard as it is, such as a voice in the player's ear. So can a `PlaySoundEvent`.
- Every sound gets the reverb of the listener's room, not of its own, and every surface absorbs alike.

## The clip

A clip is a wav, mp3 or flac file. The game keeps the whole of it in memory as 16-bit samples, so nothing is streamed, and the longest one is about 23 minutes of stereo. A server plays nothing and leaves the samples out: `samples()` is empty there, while `duration()` tells the length as everywhere. A sound that loops always loops the whole clip.

As many sounds can play at once as the project's `voiceLimit` says, `Audio::DEFAULT_VOICE_LIMIT` unless it says another. Past that, a new sound takes the place of one with a lower `priority`, or of a quieter one with the same. A sound on a bus the player turned down counts as quieter. So give music a higher priority than the rest, and it is never cut. A sound that loops and loses its place, or finds none, waits in silence and plays on from where it was once it is among the loudest again, so the `playing` of its source stays true. A sound without `loop` that loses its place ends, and one that finds none does not play: the `playing` of its source turns false, as if its sound had ended.

Without a sound device, the engine runs in silence, logs that once, and opens a device when there is one. Meanwhile a sound without `loop` ends at once, so code that waits for its end goes on.

On Windows a running game stays on the device that it opened, also when the player picks another one or plugs in a headset. It takes the new one when the old one stops, or when the game starts next.
