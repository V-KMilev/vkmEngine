# Settings

Every setting that a scene or a project keeps, with its default and what it is for. A scene's settings are saved in the scene file, and a project's in its project file.

<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->

## The scene's

### Environment

What holds for the whole scene: the sky, the night sky, the weather, how its spaces sound, its waves, and how finely its light is baked. `#include "ecs/settings/environment.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `sky` | `SkySettings` |  |  |  |
| `night` | `NightSkySettings` |  |  |  |
| `weather` | `WeatherSettings` |  |  | A weather to start from: it sets the clouds, the fog, the wind and what falls |
| `weatherChances` | `WeatherChances` |  |  |  |
| `acoustics` | `AcousticsSettings` |  |  |  |
| `waves` | `WaveSettings` |  |  |  |
| `bakedLight` | `BakedLightSettings` |  |  |  |

### SkySettings

The sky, and the light that the scene gets from it. `#include "ecs/settings/sky_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `hdrPath` | `std::string` |  |  | The sky's image, an .hdr of the project's |
| `intensity` | `float` | `1` | 0 to 10 | How bright the sky is, and the light that comes from it |
| `showSkybox` | `bool` | `true` |  | Off hides the sky's picture; it still lights the scene |
| `procedural` | `bool` | `true` |  | Bakes an atmosphere instead of the HDR, and drives the key light |
| `mie` | `float` | `5` | 0 to 10 | Haze: the white round the sun; 1 is pristine air |
| `sunDiscIntensity` | `float` | `5` | 0 to 20 | The drawn sun per unit of its light |
| `sunElevation` | `float` | `50` | -90 to 90 | Degrees above the horizon; below zero is night |
| `sunAzimuth` | `float` | `30` | -180 to 180 | Degrees around the horizon, from +Z toward +X |
| `lightColor` | `glm::vec3` | `{1, 0.96, 0.9}` |  | The key light's color with the sun overhead |
| `lightIntensity` | `float` | `3` | 0 to 20 | The sun's light overhead; the sky follows it |

### NightSkySettings

How the sky looks and lights the scene at night. `#include "ecs/settings/night_sky_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `radiance` | `glm::vec3` | `{0.004, 0.006, 0.014}` |  | Lights the scene after dark, so night is dark, not black |
| `moonIntensity` | `float` | `1.2` | 0 to 10 | How bright the moon looks; its halo follows |
| `moonlightColor` | `glm::vec3` | `{0.55, 0.65, 1}` |  | The key light's color after dark |
| `moonlightIntensity` | `float` | `0.12` | 0 to 2 | How much the moon lights the world |

### WeatherSettings

The weather that is asked for, to which the scene's own glides (WeatherSystem). `#include "ecs/settings/weather_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `clouds` | `float` | `0` | 0 to 1 | How much of the sky they cover: 0.5 leaves gaps for the sun, 1 none. Over a procedural sky only |
| `fog` | `float` | `0` | 0 to 1 | How thick it lies: 0.2 a mist, 0.5 hides what is 120 m off, 1 what is 15 m off. A thick one hides the sun. The lights shine through it, and a gale whirls it up over the ground |
| `rain` | `float` | `0` | 0 to 1 | How hard it rains: 0.1 a drizzle, 0.5 a steady rain, 1 a downpour. It gathers the clouds it needs |
| `snow` | `float` | `0` | 0 to 1 | How hard it snows: 0.1 a few flakes, 0.5 a steady snowfall, 1 a blizzard. It gathers clouds as rain does, and lies on what is open |
| `snowDepth` | `float` | `0` | 0 to 1 | How deep snow lies on open ground, in meters, whether or not more falls: 0.1 hides the grass, 0.5 buries a bench. It grows and melts over minutes |
| `ice` | `float` | `0` | 0 to 1 | How far still water is frozen over: 0.7 closes it within minutes, and it carries who walks there, 1 is thick and white. Under 0.5 it stays open in places. The more waves a water takes, the later it freezes, and the open sea never does |
| `lightning` | `float` | `0` | 0 to 1 | How often it strikes, with its thunder: 0.3 a storm far and wide, 1 a strike every few seconds |
| `fogHeight` | `float` | `0` | -1000 to 1000 | The world height up to which the fog is thickest |
| `fogFalloff` | `float` | `120` | 0.1 to 1000 | Over how many meters above Fog Height it thins to a third: 3 lies low over the ground, 120 stands high over the houses |
| `fogIndoors` | `float` | `0` | 0 to 1 | How much of the fog lies under a roof too: 0 none, 1 all of it, as for a cave or a hall |
| `fogColor` | `glm::vec3` | `glm::vec3(1)` | 0 to 1 | The tint of the light that the fog scatters: white for water, darker for smoke, brown for dust |
| `windSpeed` | `float` | `0` | 0 to 60 | Between the gusts, in m/s: 3 stirs leaves, 8 moves branches, 20 is a gale, 33 a hurricane |
| `windDirection` | `float` | `0` | -360 to 360 | Degrees round from +Z toward +X: the way the wind blows |
| `gusts` | `float` | `0.5` | 0 to 1 | How far the wind swells and drops: 0 blows evenly |
| `changeSeconds` | `float` | `20` | 0 to 600 | How long the weather takes to become this one |

### WeatherChances

How a scene's weather changes by itself: how long each one stays, and how often each preset comes beside the others. `#include "ecs/settings/weather_chances.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `minutes` | `float` | `0` | 0 to 1440 | How many minutes each weather stays, also one that the game asked for, until the next is picked at random from those below. 0: it never changes by itself |
| `clear` | `float` | `1` | 0 to 1 | How often the sky is clear, beside the others: 0 never |
| `cloudy` | `float` | `1` | 0 to 1 | How often it is cloudy and dry, beside the others: 0 never |
| `fog` | `float` | `0.2` | 0 to 1 | How often fog lies, beside the others: 0 never |
| `rain` | `float` | `0.5` | 0 to 1 | How often it rains, beside the others: 0 never |
| `storm` | `float` | `0.2` | 0 to 1 | How often a storm comes, beside the others: 0 never |
| `hurricane` | `float` | `0` | 0 to 1 | How often a hurricane comes, beside the others: 0 never |
| `snow` | `float` | `0` | 0 to 1 | How often it snows, beside the others: 0 never |
| `blizzard` | `float` | `0` | 0 to 1 | How often a blizzard comes, beside the others: 0 never |
| `sandstorm` | `float` | `0` | 0 to 1 | How often a sandstorm comes, beside the others: 0 never |

### AcousticsSettings

How the world sounds. `#include "ecs/settings/acoustics_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `enabled` | `bool` | `true` |  | Sound follows the colliders: muffled behind them, ringing in rooms |
| `reverb` | `float` | `1` | 0 to 2 | Scales the room's reverberation; 0 keeps the muffling alone |
| `weather` | `float` | `1` | 0 to 2 | How loud the rain, the wind and the thunder are: 0 for a game that plays its own. Steps in snow then sound of the ground |

### WaveSettings

The waves of the scene, which the wind makes. `#include "ecs/settings/wave_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `shape` | `WaveShape` |  |  | What the waves are made from: their spectrum, swell and ripples |
| `calmCenter` | `glm::vec2` | `glm::vec2(0)` | -100000 to 100000 | World X and Z where the waves are whole |
| `calmRadius` | `float` | `0` | 0 to 100000 | Past it the waves begin to fade |
| `stillRadius` | `float` | `0` | 0 to 100000 | Where they are gone; inside the calm radius never |

### WaveShape

The settings that decide the form of the waves. `#include "ecs/settings/wave_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `windSpeed` | `float` | `8` | 0 to 40 | Measured ten meters up; the waves' energy grows nearly with its square |
| `windDirection` | `float` | `0` | -360 to 360 | Degrees round from +Z toward +X: the way the waves roll |
| `fetch` | `float` | `100` | 0.1 to 2000 | Kilometers of open water the wind has blown over |
| `depth` | `float` | `0` | 0 to 500 | Water under the waves: shallower slows them and flattens the long ones; 0 is deep |
| `spread` | `float` | `0.5` | 0 to 1 | 0 every wave rolls with the wind, 1 from all ahead of it |
| `choppiness` | `float` | `0.7` | 0 to 1 | 0 round swells, 1 crests drawn to a point |
| `heightScale` | `float` | `1` | 0 to 10 | Scales the heights the spectrum gives |
| `minWavelength` | `float` | `2` | 0.1 to 1000 | Shorter are ripples, drawn per pixel; water's vertices lie half of it apart |
| `maxWavelength` | `float` | `200` | 0.2 to 5000 | The longest wave |
| `seed` | `uint32_t` | `1` | 0 to 1000000 | Which waves and ripples: their heights and phases |

### BakedLightSettings

How finely the shadows and the sky that a bake lays on fixed meshes are kept. `#include "ecs/settings/baked_light_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `detail` | `float` | `8` | 1 to 32 | Texels a meter of the baked shadows; twice the detail takes four times the memory |

### PhysicsSettings

The settings of the physics world, read in each fixed step. `#include "ecs/settings/physics_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `gravity` | `glm::vec3` | `{0, -9.81, 0}` | -30 to 30 | The world's gravity: past vkmPhysics' MAX_ACCELERATION at a body's gravityScale, the body is left out |
| `subSteps` | `int` | `4` | 4 to 16 | The solve's sub-steps in each step of the physics, by default vkmPhysics' fewest, the cheapest it holds: more holds heavier loads, at more cost. A tick is one step, or several below 60 ticks a second |

## The project's

The tables leave out a project's `actions`: [Listing actions](../input.md#listing-actions) says how to write them.

### Project

What a project.json says about its game. `#include "io/project/project.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `name` | `std::string` |  |  | Titles the window and names the project everywhere, the folder of the player's files too while playerFolder is empty |
| `playerFolder` | `std::string` |  |  | The folder of the player's saves, settings and logs, on their computer; none takes the game's name. Before you rename a game that players have, write its old name here. Give no two games the same one |
| `icon` | `std::string` |  |  | The game's icon, its window's and its executable's: a small square PNG in the project; none wears the engine's |
| `version` | `std::string` |  |  | The game's own version: it names the packages, and a server takes only players who have the same |
| `engineVersion` | `std::string` |  |  | The engine release it is made for; `vkm update` moves it to this one |
| `entryScene` | `std::string` |  |  | The scene the runtime and the server boot, relative to the project root |
| `tickRate` | `uint32_t` | `64` | 4 to 480 | Simulation ticks a second, at both ends |
| `maxPlayers` | `uint32_t` | `10` | 0 to 64 | Seats this game has; one more is refused |
| `netPort` | `uint16_t` | `27750` | 1024 to 65535 | Where the game is served unless a run passes --port |
| `maxLag` | `float` | `1` | 0 to 5 | The longest round trip, in seconds, that is made up for: past it a client's movement is no longer corrected and a shot is judged late |
| `voiceLimit` | `uint32_t` | `128` |  | Sounds that play at once: past it the weakest gives way, and each one more costs mixing time |
| `soundBuses` | `std::vector<std::string>` |  |  | The game's sound buses by name, such as Music. Each is a volume the player sets under the master, for the sounds that name it. The volume is kept by the name. When one goes or takes another name while a game plays, a sound already playing may follow the wrong volume until it starts again |
| `defaultSoundBus` | `std::string` |  |  | The bus in soundBuses for a sound that names none. Empty plays such a sound under the master alone |
| `splash` | `std::vector<SplashEntry>` |  |  | Logos shown after the engine's own, in order |
| `fonts` | `std::vector<std::string>` |  |  | The game's own font files, by their path from the project's root, as a UI Text names them |
| `loading` | `LoadingScreen` |  |  | The game's own loading screen, by scene |
| `choices` | `std::vector<NamedValue>` |  |  | The game's own choices for the player, such as its crosshair, each with its value until the player picks one. A UISetting with Game shows and sets one, and a behavior reads it with choice() |
| `render` | `RenderSettings` |  |  | What the game looks like, as its author left it |

### SplashEntry

A logo that a project shows at startup. `#include "io/project/project.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `image` | `std::string` |  |  | The image to show, by its path from the project's root |
| `seconds` | `float` | `1.5` | 0.1 to 10 | Seconds it stays at full opacity; the fades add to it |

### LoadingScreen

A game's own loading screen: a picture that fills the screen while a scene loads, the engine's steps over its foot. `#include "io/project/project.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `picture` | `std::string` |  |  | The picture shown while a scene loads, by its path from the project's root; none shows the engine's own screen |
| `scenes` | `std::vector<ScenePicture>` |  |  | The scenes that show a picture of their own while they load, in place of `picture` |

### ScenePicture

The picture that one scene shows while it loads. `#include "io/project/project.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `scene` | `std::string` |  |  | The scene, by its path from the project's root |
| `picture` | `std::string` |  |  | The picture shown while it loads, by its path from the project's root; none shows the engine's own screen |

### RenderSettings

The render settings that a game or a user can change. `#include "io/project/render_settings.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `tonemap` | `Tonemap` | `Tonemap::ACES` | ACES, Hable | How the frame's light is landed in the display's range |
| `exposure` | `float` | `1` | -8 to 8 | Stops before the tonemap: +1 doubles the light, -1 halves it |
| `autoExposure` | `bool` | `false` |  | Adapt the exposure to the frame's brightness, as an eye does |
| `exposureMinimum` | `float` | `-4` | -12 to 4 | The adapted stops' floor, before Exposure is added |
| `exposureMaximum` | `float` | `8` | -4 to 12 | The adapted stops' ceiling, before Exposure is added |
| `gradingLut` | `std::string` |  |  | A strip the frame is graded through after the tonemap; Neutral changes nothing |
| `gradingStrength` | `float` | `1` | 0 to 1 | How much of the graded color replaces the frame's |
| `msaaSamples` | `uint32_t` | `4` | 1, 2, 4, 8 | Scene-pass MSAA; the post chain runs on the resolved buffer |
| `renderScale` | `float` | `1` | 0.5 to 1 | The scene's resolution as a share of the viewport's; the UI stays sharp |
| `textureAnisotropy` | `uint32_t` | `16` |  | Samples along a stretched footprint, so ground keeps its detail far off |
| `gtao` | `bool` | `true` |  | Ground-truth ambient occlusion, applied to the indirect light |
| `bloom` | `bool` | `true` |  | Bright light bleeds into its surroundings |
| `ssr` | `bool` | `true` |  | Screen-space reflections: glossy surfaces reflect what the screen shows |
| `ssrHalfResolution` | `bool` | `false` |  | A reflection ray every two by two pixels: cheaper, coarser where one lands |
| `occlusionCulling` | `bool` | `false` |  | Cull hidden geometry on the GPU; it pays only where the GPU bounds the frame |
| `shadowResolution` | `uint32_t` | `4096` | 1024, 2048, 4096 | A held shadow layer's edge; the largest tile is half of it; costly to raise |
| `softShadows` | `bool` | `true` |  | A sun with a size filters what moves under it; off, one compare |
| `probeResolution` | `uint32_t` | `256` | 128, 256, 512, 1024 | A reflection probe's cube face edge; memory and bake time grow with its square; changed, every probe bakes again |
