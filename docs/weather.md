# Weather

The weather is one setting of the scene, and everything outdoors follows it. Clouds drift, fog closes the view, rain and snow fall and stay on the ground, and water freezes over. Lightning strikes, and the grass, the trees and the smoke follow the wind. The rain, the wind and the thunder are heard. A game changes it in one line, and it turns into the new weather over some seconds. Read this page before you give a level its weather, or before you change how a part of it is made.

## The ideas

- **What is asked for** is the scene's `WeatherSettings` (`Environment::weather`), in the editor's **World** row. It is saved with the scene. As it stands at first, there is no weather, and a scene without any pays nothing for it.
- **The weather that is there** glides to it over `changeSeconds`. A scene begins in the weather it asks for.
- **The clouds** are one layer of them, high over the scene. They hide the sun, shade the ground and make the light of the sky gray.
- **The air** is what one sees through: fog, and what rain, snow and a gale fill it with.
- **The rain** falls from the clouds, wherever nothing stands over the ground. It wets what it falls on.
- **The snow** falls in the same places. It whitens what faces up, lies deep, and keeps the tracks of what moves through it. In the cold, still water closes with **ice**.
- **The lightning** flashes in the clouds or strikes the ground, and lights up what lies open to the sky. Its thunder comes later, by the time that sound takes.
- **The wind** blows over the whole scene with one speed and one direction. **Gusts** swell and drop in it and move with it, so one rolls over a meadow and reaches the trees behind it later.
- **The sounds** of the rain, the wind, the thunder and the steps in snow are recordings that come with the engine. Indoors the weather is duller, and the rain drums on the roof.
- **What sways** is a value of the material (`MaterialAsset::sway`). A wall has none, a tree a little and grass a lot.

## Changing it

In the editor, set it in **World > Weather**: pick one there, from Clear to Sandstorm, or move the sliders. What you set is there at once, in play too.

A behavior asks for other weather in the same place (`ecs/settings/environment.h`), by its name or by its values:

```cpp
WeatherSettings& weather = scene().environment().weather;
weather.set(WeatherPreset::Storm);
weather.windDirection = 90.0f;
weather.changeSeconds = 30.0f;
```

Ask once for each change. Asked for something else on the way, the weather turns from where it is and begins its seconds again, so a game that asks for a little more in every tick would wait for ever: set `changeSeconds` to 0 when your own code eases.

**What it does at one place** is `weatherAt` (`system/weather/weather_sample.h`): how hard it rains and snows there, the wind with its gusts, and how wet or white the ground is. Under a roof that has a body (a Rigidbody and a Collider) nothing falls, but for what the wind drives in at its open sides. This sends somebody indoors, and lets the wind push a sail, as it pushes no body by itself:

```cpp
const WeatherSample here = weatherAt(worldPosition());
if (here.rain > 0.3f) goIndoors();
push(entity(), 20.0f * dt * glm::vec3(here.wind.x, 0.0f, here.wind.y), worldPosition());  // in onFixedUpdate(float dt)
```

**In a network game the server decides.** Every player sees its weather at the same moment, also one who joins in the middle of a change. What a client's own scene asks for changes nothing.

## Limits

- The clouds are far away: a mountain does not reach into them, and an eye that flies among them sees them as from below.
- The bounced light in a room and what a reflection probe shows take the clouds' shade on average, not of each cloud.
- Baked light, probes and the maps of lamps' baked shadows show plants as they stand in still air, and probes show the ground dry and bare.
- Figures keep no rain off, and neither does what sways, such as the leaves of a tree. The rain and the snow fall through them.
- Deep snow lies to about 50 m round the eye, and is painted on farther off. Nobody sinks in, and each player sees only the tracks that were made near them.
- No water runs down a wall or the camera. A flash of lightning casts no shadows, and no tree burns.
- A skinned mesh, a viewmodel and water do not sway. A branch that sways away still stops a ball where it stood.

## What it talks to

- **[script](script.md)** asks for the weather and reads the wind.
- **[render](render.md)** draws all of it on the graphics card, and bends what sways.
- **[water](water.md)** freezes over, and its ice carries what comes onto it.
- **[audio](audio.md)** plays the weather's sounds and the steps in snow, and finds out how far the ear is sheltered.
- **[terrain](terrain.md)** grows plants with materials that sway.
- **[particle](particle.md)** lets the air carry its particles.
- **[net](net.md)** brings the server's weather to every player. It also gives the moment the weather follows from, so that a tick that runs again finds the same wind, and every player sees the same lightning.

## Go deeper

| To | Read |
|---|---|
| Set the clouds, the fog, the rain, the snow, the ice, the storm, the wind and the sounds of a level | [Weather in a level](weather/using.md) |
| Let it change by itself, begin a match in a weather, and hear of a change or a strike | [Weather in a level](weather/using.md#how-it-changes) |
| See every field | [Settings](reference/settings.md) |
| Plant what sways | [Make a terrain](recipes/make-a-terrain.md) |
| Know how the clouds, the rain, the snow, the air and a flash are made | [Inside the weather](weather/inside.md) |
| Know how the weather is heard | [Inside audio](audio/inside.md#the-weather) |
| Know how the shadows of what sways are kept apart | [Inside the lighting](render/lighting-inside.md#shadow-atlas) |

## Where the code is

- `src/engine/ecs/settings/weather_settings.h` is what a scene asks for. The files named `weather_` beside it are one change of the weather, how it changes by itself, and what it leaves on the ground.
- `src/engine/system/weather/` follows what is asked for. What it makes, the weather of the moment, is in `src/engine/core/frame/weather/`.
- `src/backend/opengl/offline/gl_clouds.h`, `src/backend/opengl/pass/scene/gl_weather_pass.h` and `src/backend/opengl/frame/snow/` draw the clouds, what falls and what lies. [Inside the weather](weather/inside.md#key-files) names the rest.
- `src/engine/system/audio/weather_sounds.h` plays the recordings, which lie in `assets/engine/weather/`.
