# Saves and settings

How to save a player's progress, and how to let the player choose the graphics, the volume and the keys. The engine keeps those three choices for the next time. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Save a player's progress

`playerFile` gives the path of a file in the player's own folder. The file holds JSON, and a missing one reads as empty:

```cpp
const auto file = playerFile("progress.json");
nlohmann::json save = readOwnFile(file);
save["best"] = std::max(save.value("best", 0), score);
writeOwnFile(file, save);
```

## Show a key, and let the player change it

`input().keyName("Jump") + " jumps"` is a hint that stays right when the key changes. On a page of controls, take the next key that is pressed. Do it in `onRealtimeUpdate`, which also runs while a menu holds the game ([Rebinding](../input.md#rebinding)):

```cpp
if (auto key = input().struck()) input().rebind("Jump", {*key});
```

## Let the player choose the graphics

`graphics().setQuality(GraphicsPreset::High)` applies a tier. For one setting, change a copy and give it back. An effect that the project has off stays off, so show what `graphics().settings()` says afterwards:

```cpp
RenderSettings settings = graphics().settings();
settings.bloom          = on > 0.5f;
graphics().set(settings);
```

## Let the player choose the volume

`sound().setVolume(value)` takes 0 to 1, and `sound().volume()` says what it is now. A slider does the rest ([Screens](screens.md#make-a-button-a-slider-a-toggle-or-a-choice)).
