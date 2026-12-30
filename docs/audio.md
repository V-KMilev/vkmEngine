# Audio

Audio plays a game's sounds. A sound comes from a place in the world and is heard from another place, so it gets quieter with distance and is muffled behind a wall. Read this page before you add a sound, or before you change how sounds reach the loudspeaker.

## The ideas

- **A clip** is a sound file that the engine has loaded: a wav, an mp3 or a flac.
- **An `AudioSource`** is a component that plays one clip from where its entity is, like a loudspeaker that you put somewhere. It plays one sound at a time.
- **An `AudioListener`** is the ear. The world is heard from where its entity is. Most games put it on the character or leave it out, and then the camera hears.
- **A one-shot** is a sound that needs no entity, such as a bang. Your code asks for it at a place, and it plays once.
- **Footsteps** are heard with no code: a `GroundSound` says what a ground sounds like, and `Footsteps` on a character plays it at its clips' markers and as it lands. In snow, a step sounds of snow.
- **Spatial or flat.** A spatial sound fades with distance and comes from one side. A flat sound is the same everywhere, for music and menus.
- **A voice** is one sound that is being played. There is a limit to how many play at once, and a sound with a higher priority keeps its voice.
- **Acoustics** shape a sound by the world around it. Walls muffle it, and a hall makes it ring. The engine works this out from the colliders, so you author nothing.
- **The weather** is heard by itself: a scene with rain, wind or lightning sounds like it.
- **The player's volume** is one slider for the whole game. A bus is a group of sounds with a slider of its own under it, such as the music.

## How a sound is heard

Sound runs once a frame, after everything has moved. The engine finds the ear, then looks at each source: one that should play and does not is started, and one that should not is stopped. It hands each playing sound's place and loudness to vkmAudio, the library that mixes them and talks to the sound device.

The acoustics come from rays, cast from the ear against the world's colliders. Rays toward a sound tell how much of it a wall blocks. Rays in all directions tell how large and how closed the room is.

A paused game keeps playing its music and its menu sounds. When a computer has no sound device, the game runs on in silence.

## What it talks to

- **[script](script.md)** starts sounds: it sets a source to play, or asks for a one-shot.
- **[ecs](ecs.md)** says where each source is in this frame, and which are hidden. A hidden source is silent.
- **[physics](physics.md)** answers the rays of the acoustics, and says what a character stands on and when it lands.
- **[animation](animation.md)** sends the markers at which a foot comes down.
- **[render](render.md)** gives the camera, which is the ear when a scene has no listener.
- **[weather](weather.md)** says how hard it rains and blows, when lightning strikes, and where snow lies.
- **[resource](resource.md)** holds the clips, and [pipeline](pipeline.md) makes them from sound files.
- **[editor](editor.md)** plays a clip on its own when you listen to it, and holds every sound when you press Pause.

## Go deeper

| To | Read |
|---|---|
| Play a sound, place the ear, set the volume, know what a pause does | [Audio in a game](audio/using.md) |
| Change how sources reach the mixer, or how acoustics are measured | [Inside audio](audio/inside.md) |
| See every field of a source and a listener | [Components](reference/components.md#audio) |
| Know how the rain, the wind and the thunder are heard | [The sounds of the weather](weather/using.md#the-sounds) |
| Hear a character step and land | [Footsteps](audio/using.md#footsteps) |
| Play a sound in a few lines of code | [Sound and animation](recipes/sound-and-animation.md) |
| Know how voices are mixed and rooms are measured | vkmAudio's own guide, `modules/vkmAudio/docs/how-it-works.md` |

## Where the code is

- `src/engine/system/audio/` holds the systems: `audio_system.h` runs each frame, `footstep_system.h` listens for steps and landings, `weather_sounds.h` plays the weather, and `audio_events.h` has the request for a one-shot.
- `src/engine/ecs/component/audio/` holds the components.
- `src/engine/ecs/settings/acoustics_settings.h` holds what a scene sets for its acoustics.
- `src/engine/core/player_settings.h` holds the player's volumes.
- `modules/vkmAudio/` is the library. It owns the sound device and every thread that plays.
