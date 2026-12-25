# Saves and settings

How to save a player's progress, and let the player choose the keys, the graphics, the volume, the mouse and the field of view. The engine keeps these choices for next time, and a settings screen needs no code for them. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Save a player's progress

Keep it in a struct of your own, and list its fields in a reflect block. `playerFile` gives the path of a file in the player's own folder. A field that the file lacks reads as the struct's default, and so does every field of a missing or damaged file. A damaged one is kept beside the new one, as `progress.json.damaged`. A save is written at once, and a worker waits for the disk to have it:

```cpp
struct Progress { int best = 0; };  // in a header, with the reflect block
VKM_REFLECT_BEGIN(::Progress)
    VKM_F(best)
VKM_REFLECT_END()

const auto file   = playerFile("progress.json");  // in a behavior
Progress progress = readOwnFile<Progress>(file);
progress.best     = std::max(progress.best, score);
writeOwnFile(file, progress);
```

## Show a key, and let the player change it

`input().keyName("Jump") + " jumps"` is a hint that stays right when the key changes. On a page of controls, add a `UIKeyBinding` with the action's name to a button. The button shows the key, and a click takes the next key that is pressed, or Escape gives up ([Key buttons](../ui/using.md#key-buttons)). From code, `input().rebindOnNextPress("Jump")` does it.

## Let the player choose the graphics

Add a `UISetting` with `Quality` to a choice of the tiers, with one of the options under it, such as `Shadows`, `AntiAliasing` or `Bloom`, or with `Fullscreen`, `VSync` or `FrameCap` ([Settings](../ui/using.md#settings)). With `ShowStats`, a toggle shows each text with a `UIStats`, such as one in a corner of the HUD: the frame rate and the ping, or the frame times and the loss it lists. An effect that the project has off stays off. From code, change a copy of the player's settings and give it back:

```cpp
PlayerSettings chosen = playerSettings();
chosen.graphics.setQuality(GraphicsPreset::High);
chosen.graphics.bloom = false;
setPlayerSettings(chosen);
```

## Let the player choose the volume

Add a `UISetting` with `Volume` to a slider from 0 to 1, and name a text at its right as its `readout` to show the volume as a percent. With the `name` of a bus, such as Music, it sets that bus's volume instead ([buses](../audio/using.md#the-players-volume)). In code it is `playerSettings().volume`, 0 to 1 ([Screens](screens.md#make-a-button-a-slider-a-toggle-or-a-choice)).

## Let the player choose the mouse and the field of view

Add a `UISetting` with `MouseSensitivity` or `FieldOfView` to a slider or a choice, and `InvertY` to a toggle. A `FollowCamera` turns by the mouse, and a camera with `takesPlayerFov` draws at the field of view. Code of yours that turns the view multiplies its speed by `playerSettings().mouseSensitivity`, and turns up and down the other way when `invertY` is set. `fieldOfView` there is vertical, in radians, and empty until the player chooses one.
