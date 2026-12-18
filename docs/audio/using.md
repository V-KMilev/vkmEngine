# Audio in a game

This page is for anyone who adds sound to a game. It says how to play a sound from a thing or from a place, and where the world is heard from. It also covers the player's volume, what a pause does, and how walls and rooms change a sound.

## A source

An `AudioSource` plays at most one sound at a time, and has no `play()` call. `playing` says what the source should do: write it to start or stop the sound, and read it to learn that a sound without `loop` has ended.

```cpp
get<AudioSource>().playing = true;                        // start

const AudioSource* door = scene().tryGet<AudioSource>(m_door);
if (door && !door->playing) openTheDoor();                // it ended
```

- Setting `playing` on a source that plays already does nothing. A source that is given another clip while it plays starts that clip.
- Every stop fades out for a moment, so it never clicks. For a longer fade, let a behavior lower the `volume`.
- With `playOnStart` on, the source starts by itself once the game's time passes. So a scene that is open in the editor is quiet until Play.
- A hidden source is silent. Once it is shown, a sound that was `playing` starts from its beginning, and so does one with `playOnStart` ([hiding](../ecs/hierarchy.md#hiding)).

## A sound with no entity

```cpp
playSoundAt(footstep, position, 0.55f);                       // in a behavior
events().emit(PlaySoundEvent::at(handle, position, 0.55f));   // anywhere else
```

Use this for a sound that nothing goes on making, or one that comes again before the last has ended, such as footsteps. Nothing can stop or move the sound later. When a client runs a tick again for the network, its sounds are not heard a second time.

## Where it is heard from

A spatial source is at full volume up to `minDistance` and silent at `maxDistance`. Its `rolloff` says how it fades between the two. With `spatial` off it sounds the same everywhere, for music and menus.

A source that starts out of range still starts, because it may move closer. A one-shot out of range is dropped.

**Use mono clips for spatial sounds.** A mono clip moves from one side to the other as its source passes. The right channel of a stereo clip is never heard on the left, so the sound only leans to a side. The engine warns about such a clip and plays it as it is.

**The listener is a component of its own,** so a third-person game can hear from the character and look from the camera. Of several active listeners, the one with the lowest entity number is used. With none, the active camera hears, at the player's volume alone.

**Volumes are linear gains**: 0.5 is half the amplitude, which does not sound half as loud. A slider of your own must convert its position first. The player's volume, below, does that for you.

## The player's volume

`sound()` holds how loud the whole game plays, which is the player's own choice. Call `sound().setVolume(value)` from the slider in the options menu, 0 for silent and 1 for full.

- **The slider's middle sounds about half as loud,** in every game, because the engine turns the value into a gain by one curve, the square (`Sound::gain`).
- **The scene has a level of its own,** `AudioListener::volume`, and the two are multiplied. A negative level, or one that is not a number, is heard as silence.
- **A shipped game remembers the choice** in the player's `sound.json` (`Sound::persistChoicesIn`). The editor drops what a game set when you press Stop.

## Pause

When a game pauses, its sounds go on, so the music and the clicks of a menu are heard. Only `playOnStart` waits for the game's time.

The editor's Pause is something else: it holds every sound and lets it go on afterwards. Stop in the editor ends every sound. Neither ever happens in a shipped game.

## Acoustics

The static and kinematic colliders of the world shape what is heard. A sound behind a wall is quieter and duller. The room around the listener adds a reverb: none in the open, a long one in a hall.

- A scene can turn acoustics off, or scale the reverb, in its environment (`AcousticsSettings`).
- A spatial source can turn its own `acoustics` off, to be heard as it is, such as a voice in the player's ear. So can a `PlaySoundEvent`.
- Every sound gets the reverb of the listener's room, not of its own, and every surface absorbs alike.

## The clip

A clip is a wav, mp3 or flac file. The game keeps the whole of it in memory as 16-bit samples, so nothing is streamed, and the longest one is about 23 minutes of stereo. A sound that loops always loops the whole clip.

As many sounds can play at once as the project's `voiceLimit` says, `Audio::DEFAULT_VOICE_LIMIT` unless it says another. Past that, a new sound takes the place of one with a lower `priority`, or of a quieter one with the same. When there is none, it does not play. So give music a higher priority than the rest, and it is never cut. The `playing` of a source that lost its place turns false, as if its sound had ended.

Without a sound device, the engine runs in silence, logs that once, and opens a device when there is one. Meanwhile a sound without `loop` ends at once, so code that waits for its end goes on.
