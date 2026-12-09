# Saves and settings

How to save a player's progress, and how to let the player choose the keys, the graphics, the volume, the mouse and the field of view. The engine keeps these choices for the next time, and a settings screen needs no code for them. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Save a player's progress

Keep it in a struct with a reflect block, such as a `Progress` with a `best` field. `playerFile` gives the path of a file in the player's own folder. A missing or damaged file reads as the struct's defaults, and so does a field that the file lacks:

```cpp
const auto file   = playerFile("progress.json");
Progress progress = readOwnFile<Progress>(file);
progress.best     = std::max(progress.best, score);
writeOwnFile(file, progress);
```

## Show a key, and let the player change it

`input().keyName("Jump") + " jumps"` is a hint that stays right when the key changes. On a page of controls, add a `UIKeyBinding` with the action's name to a button. The button shows the key, and a click takes the next key that is pressed, or Escape gives up ([Key buttons](../ui/using.md#key-buttons)). From code, `input().rebindOnNextPress("Jump")` does the same.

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

Add a `UISetting` with `MouseSensitivity` or `FieldOfView` to a slider or a choice, and `InvertY` to a toggle. A `FollowCamera` turns by the mouse, and a camera with `takesPlayerFov` draws at the field of view. In code they are `mouseSensitivity`, times the game's own, `invertY` and `fieldOfView`, vertical and in radians, of the same `PlayerSettings`.

A camera of your own takes the field of view with `takesPlayerFov`, and a look of your own reads `playerSettings()`.
