# Weather


## The ideas

- **What is asked for** is the scene's `WeatherSettings` (`Environment::weather`), in the editor's **World** row. It is saved with the scene. As it stands at first, there is no weather, and a scene without any pays nothing for it.
- **The weather that is there** glides to it over `changeSeconds`. A scene begins in the weather it asks for.
- **What sways** is a value of the material (`MaterialAsset::sway`). A wall has none, a tree a little and grass a lot.

## Changing it



```cpp
WeatherSettings& weather = scene().environment().weather;
weather.changeSeconds = 30.0f;
```


```cpp
```


## Limits


## What it talks to

- **[script](script.md)** asks for the weather and reads the wind.
- **[terrain](terrain.md)** grows plants with materials that sway.
- **[particle](particle.md)** lets the air carry its particles.

## Go deeper

| To | Read |
|---|---|
| See every field | [Settings](reference/settings.md) |
| Plant what sways | [Make a terrain](recipes/make-a-terrain.md) |
| Know how the shadows of what sways are kept apart | [Inside the lighting](render/lighting-inside.md#shadow-atlas) |

## Where the code is
