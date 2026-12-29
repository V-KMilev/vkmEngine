# Inside audio

This page is for anyone who changes how the engine's sounds reach the mixer. It says what happens in a frame, how the walls and the room are measured, how the weather is heard, and how to run the engine without a sound device. Read [Audio in a game](using.md) first.

Keep this split: **the engine owns everything that has a name, and the library owns everything that has a thread.** Only vkmAudio includes miniaudio. Only the main thread may call the device. The way a voice takes through the mixer is told in `modules/vkmAudio/docs/how-it-works.md`.

## The frame

`AudioSystem` runs in the Transform stage. The hierarchy has worked out where everything is by then, so a source under a parent is heard from where this frame put it. The simulation is done too, so a sound that was asked for in this frame starts in this frame. Each frame it does this:

1. Set the master gain, which is the listener's `volume` times the square of the player's (`gainOf`), and each bus's, the square of the player's volume for it. Place the ear.
2. Measure the room again, when it is time to.
3. Go through each `AudioSource` that plays or waits to play on start, and start or update its voice. A voice whose source was passed by, a spent one-shot or a hidden source, stops. A one-shot stays on its entity once spent, and costs a frame no more than being passed by.
4. Start the one-shots that were asked for.
5. Bring the [weather's sounds](#the-weather) up to the weather of this frame.

**A world played alone that was never seen** (`SceneChange::unseen`) starts no sound. Its sources wait, and so do the one-shots of its first frame. What it asks for while it stands still there is dropped, or a sound that comes again and again would be heard many times at once.

**When the world is replaced**, every voice stops, and the one-shots asked for in the old world are dropped. When the assets are replaced as well, every one-shot that has not started is dropped, because an old handle may now name another clip.

**The editor's Pause** calls `Audio::Device::pauseAllVoices()` and `resumeAllVoices()` from `PlaySession`, so `AudioSystem` knows nothing of it. When you listen to a clip in the editor, it goes to the device directly, without a place. It never sets `AudioSource::playing`, because that would change the scene.

`AudioSource` does not say how far its sound has played. The editor's card asks `Audio::Device::voiceCursor`.

## Acoustics

- **Walls.** Rays from the listener to a voice (`Audio::Acoustics::castOcclusionRays`) say how much of it is blocked, which sets its gain and its low-pass filter. Both move slowly, so one hears a door open. A body counts if a query sees it (`QueryFilter::sees`), and the body of the entity that makes the sound, or the nearest above it, does not block it.
- **The room.** Rays leave the listener in all directions and bounce. The last of them are kept, and a few are replaced each time, so the room changes as the listener walks (`Audio::Acoustics::Ear::reverb`).
- **How often.** The ear replaces its room rays at one pace at any frame rate, a few in nearly every frame, and gives each voice's walls their turn twice in the time its occlusion takes to follow a change, the turns spread over the frames. Rays are cast only while a sound that uses the acoustics plays, those of the room only where the scene's `reverb` is above 0, and none in a host that has no mixer. A frame that casts any gathers the colliders around the ear and the sounds once (`AudioSystem::world()`), and a frame that casts none gathers nothing.

To see the rays, play in the editor and turn on **Acoustics** under View > Show. After **Eject** they show without that.

## The weather

`WeatherSounds` plays the recordings that come with the engine (`EngineSounds`). They are read from the engine's folder on a worker, when a weather first sounds, so a game without weather never holds them. `FootstepSystem` reads those of the steps in snow in the same way, once snow lies.

- **The rain and the wind** are loops without a place. The rain has two, single drops and a roar, and the drops give way to the roar as it falls harder. The wind is as loud as it blows at the ear with the gusts in it, up to a hurricane's. It follows the gusts a little late, so that no lull cuts a hole into it.
- **A thunder** is a one-shot that waits. Each strike is noted as it begins, and is played once its sound has come from there to where the ear is by then. The farther off it was, the quieter it is. A close strike and a far one have recordings of their own, which take turns, each time at another pitch. So two thunders after each other are not the same.
- **Shelter.** Rays from the ear over the half sphere above it say how much of the sky is hidden (`coveredSky`). They are cast at the pace of a voice's walls, and only while the weather sounds. How far a room dulls the weather then goes the same way as a wall does, through the voices' occlusion. A good part of the sky may be hidden before that starts, as a street is not indoors.
- **The roof.** One more ray comes down on the ear from high above it, as the rain does. The first thing it meets is the roof that the rain falls on, and how close that is over the ear says how loud the rain drums on it (`roofOver`). So a cellar under a tall house is quiet.
- **When the world is not played,** as in the editor before Play, the loops fade out and the thunder on its way is dropped. While the world only waits for a mesh, they go on.

## No device

Without a device the mixer stays open, and vkmAudio tries the default device again from time to time. To reach that state on a computer that has sound:

```bash
PULSE_SERVER=/nonexistent ALSA_CONFIG_PATH=/nonexistent ./build/bin/vkm_runtime examples/light_the_town
```

`Audio::Device::openOffline` renders the same mix into a buffer. `tests/audio/mixing.cpp` and `tests/audio/weather.cpp` measure through it.

## Key files

- `src/engine/system/audio/audio_system.h` - `AudioSystem`, and `voiceParamsOf` in `src/engine/ecs/component/audio/audio_source.h`: what the mixer gets of a source
- `src/pipeline/import/audio_import.h` - `decodeSound`, which the cook runs
- `modules/vkmAudio/vkm_audio/` - the device, clips, decoding and acoustics (its `README.md` maps it)
