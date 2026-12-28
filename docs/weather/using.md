# Weather in a level

What the clouds, the fog, the rain, the snow, the ice, the lightning, the wind and their sounds do in a scene, and what each asks of your level. Read this page as you set the weather of a level, or when something does not get shaded, wet or moved as you expect. What the weather is and how a game changes it is on [its first page](../weather.md).

## How it changes

A change takes `changeSeconds`, and goes as one knows it from outdoors:

- **The clouds close before it rains or snows.** They close in the first half of that time, and it begins to fall in the second. When it clears up, it stops falling first, and then the sky opens.
- **The ground follows.** It takes minutes to fill its puddles, to turn white or to dry, however short the change is.
- **In a network game** the server's weather is everybody's. A client's `Environment::weather` holds what the server asked for, whatever its own code sets.

**While you edit,** the clouds drift, the rain falls and the lightning strikes as in play. The weather moves together with the effects of the scene, so the buttons on an emitter's card hold and stop it too. What you set on the Weather card is there at once, also while the game plays.

**To begin in a weather,** as a match or a loaded game does, set `atOnce` beside it. It is then there as if it had always been so, with its wet streets or its deep snow:

```cpp
scene().environment().weather.set(WeatherPreset::Snow);  // ecs/settings/environment.h
scene().state<WeatherForecast>().atOnce = true;           // ecs/settings/weather_course.h
```

The weather that a scene is saved with begins so by itself.

**To ask for it later,** such as a storm after ten minutes, use [`after`](../recipes/moving-and-acting.md#do-it-later-or-wait-between-two) in `onStart`: `after(600.0f, [this] { scene().environment().weather.set(WeatherPreset::Storm); });`

**To let it change by itself,** open **Changes by itself** on the Weather card and say how many minutes each weather stays (`Environment::weatherChances`). The scene then picks the next one at random from the presets, by the chance that each has beside the others: with Clear at 1 and Rain at 0.5, it is clear about twice as long as it rains. One at 0 never comes.

- The same one may come twice in a row. A weather that your game asks for stays its minutes too.
- It changes only while the game is played, and in a network game the server picks for everybody.
- Each comes whole, as if you had picked it. So Clear also melts the snow and the ice, within minutes.
- For a winter that lasts, for weathers of your own or for a fixed order, leave the minutes at 0 and ask for each from a behavior.

**To hear of it,** a behavior subscribes to two events (`system/weather/weather_events.h`):

```cpp
subscribe([this](const LightningEvent&) { playSound(howl); });   // in onStart
subscribe([this](const WeatherChangeEvent& change) { if (change.to.rain > 0.0f) goInside(); });
```

- **`LightningEvent`** comes with the flash of each strike. Its thunder follows.
- **`WeatherChangeEvent`** comes as the weather begins to change, with the one that was there and the one that comes. None comes for the weather that a scene begins in, nor for one that is there at once, so none when your own code eases it, and none for a player who joins after the change is over. So what has to hold for as long as it rains, such as a lamp that burns, asks `scene().environment().weather.rain` in `onUpdate` instead.

In a network game each player's computer finds both out for itself, and nothing is sent for them.

## The clouds

`clouds` says how much of the sky they cover: 0 is a clear sky, 0.5 leaves large gaps for the sun, and 1 is one closed, gray layer. They need the procedural sky (`SkySettings::procedural`), as an image of a sky has its own clouds in it, and keeps its sun in the rain and in the fog.

- **They drift** with the wind, faster than it blows on the ground, and slowly on a still day too. They change their shape on the way.
- **They light up in the sun's color,** red in the evening, and faint in the moon's at night.
- **Their shadows** have the shapes of the clouds, and move over the ground, the water, the smoke and the fog. Under a closed cover nothing outdoors casts a shadow of the sun.
- **The light of the sky** follows them: the shade is bluer under a clear sky and gray under a closed one, and so is the haze in the distance.

They cost a frame little, as the sky is not drawn anew in each: see [how the clouds are drawn](inside.md#the-clouds).

## The fog

`fog` says how thick it lies, from 0 to a fog at 1 in which one sees 15 meters. A mist at 0.2 leaves the houses across a square. From 0.6 on, no sun comes through, but for that of [an image of a sky](#the-clouds).

- **It is lit** by the sky and by each lamp near it, so a lamp stands in a halo. A shadow falls through it too, so you see shafts of light.
- **It stays outdoors.** A room, and the ground under a roof, have none. `fogIndoors` lets a share of it in: set it to 1 for a cave, or for a hall full of smoke.
- **It hides the sky too,** and a bolt of lightning far off.
- **It thins higher up.** It is thickest at `fogHeight` and below, and has a third of that `fogFalloff` meters higher. At first these are 0 and 120, so it covers the houses. A place on a mountain top needs a higher `fogHeight`. A falloff of 3 makes a mist that lies low over a meadow and lets the sun through.
- **A gale whirls it up** over the ground, as thick as it lies.
- **Its color** is `fogColor`: white for water, darker for smoke, brown for dust. The preset Sandstorm is a gale in a fog of the color of sand.

A preset says how thick it is and which color it has, and leaves the rest as you set it. So pick the preset first, and then a color of your own. In the editor, the color and that rest are under **More** on the Weather card.

## The rain

`rain` says how hard it rains, from 0 to a downpour at 1. A shower brings its clouds with it: from 0.15 on, the sky is closed, whatever `clouds` says.

- **The drops** slant with the wind and shine in the light of the lamps near them. A drizzle at 0.1 is a few fine ones. The harder it rains, the more there are and the larger they get.
- **They splash** where they land, on a pond as on the ground, and draw rings on the water.
- **A roof keeps them off.** Fewer fall close behind a house, on the side away from the wind, but the ground there gets as wet as any. The ground under a roof stays dry, but for what a strong wind drives in at its edge, by about a meter and a half at the most. This holds for whatever casts a shadow, but not for figures and plants, nor for a mesh whose **Cast Shadows** is off. A cart that rolls over a wet street leaves it wet, and a floor under a roof of its own stays dry as it goes, as in a wagon.
- **Roofs drip** from their edges while they are wet, and for a while after the rain. So do awnings and ledges, and no trees. In a strong wind fewer do, and in a hurricane none, as it tears the water off first.
- **Wet ground** is darker and smoother, the more so the rougher it was. A wall gets less wet than the ground, and grass, soil and leaves less than stone.
- **Puddles** fill the joints and the hollows of level ground first and then stand over it. They mirror the lamps, and at High and Max quality the houses and the sky between them too, and rings run over them while it rains.
- **It takes its time.** The ground is wet after some seconds, and its puddles fill in a minute or two. After the rain the ground dries in patches, its high places first, and the puddles last some minutes. A scene that begins in rain begins wet.
- **It closes the view.** In a downpour, things fade into the sky at some 250 m, and at 80 in the hardest wind, from 30 m/s on. Overhead the dark clouds show still. A strong wind drives it in sheets that one sees cross a square.
- **A gale tears spray** off the ground and the roofs.
- **A rainbow** stands opposite a low sun. It comes with a light shower that leaves gaps for the sun, such as Rain 0.05 under Clouds 0.4, or as the sky opens after a rain, and fades as the ground dries. A sun higher than 42 degrees makes none.

Wet ground is a matter of the picture alone: nothing slips on it.

## The snow

`snow` says how hard it snows, from a few flakes to a blizzard at 1. It brings its clouds as rain does, and hides far things sooner: in the hardest wind, from 30 m/s on, one sees 20 meters. Rain and snow may fall together.

`snowDepth` says how deep it lies, in meters, whether or not more falls. So a clear winter's day has a depth and no `snow`. At 0.01 it lies in patches, and from 0.02 on it covers the ground.

- **The flakes** sink slowly, sway, and are carried off by the wind. At 0.1 a few fall. A roof keeps them off as it does the rain.
- **What faces up turns white,** the ground first in its joints and in patches, and then whole. How hard it snows says how white it ends up: at 0.2 patches stay, however long it lasts. Between them the ground is wet.
- **Snow is blown in** under what keeps it off, by about a meter and a half at the most. So the ground under a cafe table is white, and the back of a deep porch is bare. No wall lets any through.
- **What moves** holds snow too, such as a crate or a cart. A mesh with a skeleton does not, so snow leaves your characters as you made them.
- **It takes its time.** The ground is white after a minute or two. Afterwards the snow melts over some minutes, and sooner in the rain. A scene that begins in snow begins white.
- **It covers decals** too. So a game that is about paint on the ground is better played without it.
- **Deep snow has a surface of its own.** It buries what is low, runs up to walls, lies on roofs and slopes down to level water. It drifts, so it is deeper in some places than in others. What is narrower than about 30 centimeters, such as a post or a rail, stands in it and carries none.
- **It lies on whatever stands still,** whether its Movable is on or off. What is new there is only coated in white until it has rested for two seconds. What moves on, such as a crate that is pushed or a cart, leaves a hollow where it stood, and is only coated in white from then on.
- **A strong wind blows it** over the ground in streams, at the height of a knee.

**Tracks.** Whatever moves through deep snow leaves its own shape in it: a foot, a wheel, a crate that is pushed. You set nothing for that. But a first-person player needs [a body that the others see](../render/using.md#the-viewmodel), as a held weapon alone has no feet. A mesh leaves a track when it casts a shadow and either has Movable on or is moved by a skeleton. Falling snow fills the tracks within minutes, and a gale sooner. They last while the player is within some 20 meters. Each picture presses one print, so on a computer that draws fewer than 20 a second those of something fast stand apart.

A step in snow [sounds of it](../audio/using.md#footsteps), but nobody sinks in or walks more slowly. So let a character's feet stand on the ground under it, and keep `snowDepth` below the knee where people walk: 0.2 shows good footprints.

## The ice

`ice` says how far still water is frozen over. Past 0.5 it closes, shows its first white cracks and carries whoever walks there, and at 1 it is thick and white. The presets Snow and Blizzard freeze it.

- **It takes its time:** a pond closes in patches, at 0.7 within two or three minutes and at 1 sooner. It thaws within a few. At 0.5 itself it takes ten minutes, so ask for 0.7 or more where people are to walk. A scene that begins in frost begins frozen.
- **Water with waves** freezes later, the more waves it takes. The open sea, which takes all of them, never does.
- **What moves in the water** stops as it closes: the waves, the ripples, the flow and the foam. What floats there is borne up onto the ice, and what sinks stays below.
- **Snow lies on it** in patches, as the wind sweeps it. Rain makes it darker and smoother.
- **Water under a roof** freezes too, such as a bath in a house.

**To walk on it,** the water needs a static Rigidbody and a Collider of its mesh: that collider is the ice, and it is there only while the water is closed. **Create > Water** gives a pool both. When it thaws, whatever stood there falls in.

A solid Collider on a water is always its ice, so it stops nothing while the water is open. Only the one of a Dynamic body is not, such as that of a crate that carries a tank.

**Whoever stands in the water** as it closes is lifted onto the ice if more than half of them is out of it. Who is deeper stays below and can still come up through it. So let a game see to it that nobody swims in a pond that freezes.

## The storm

`lightning` says how often it strikes. At 1 that is every few seconds, and at 0.3 now and then. It brings no clouds and no rain of its own, as lightning also flashes in the broken clouds of a warm evening. So ask for `rain` or `clouds` beside it.

- **A flash** lights up the clouds round it, and the ground, the walls and the rain under the open sky, the more so the nearer it is. A room gets that light only by its windows.
- **About half of the strikes** fall to the ground, and show a forked bolt behind the scenery. The others stay in the clouds.
- **The thunder** follows after about three seconds for each kilometer. A near one bangs, and a far one is quieter and rumbles.
- **It is easy on the eyes.** No second holds more than three flashes, which is the limit that guards people whom flashing light makes ill.

Every strike follows from the world's clock. So a player who joins sees the same ones as the others, and nothing is sent for them.

## The sounds

The rain, the wind and the thunder are heard as the weather makes them, with no sound of yours. The rain goes from single drops to one roar as it falls harder. The wind swells with its gusts, and is loudest in a hurricane. How loud they are is `weather` in the scene's acoustics (`AcousticsSettings`), in the editor **Weather** under **World > Acoustics**. They play on the project's [`defaultSoundBus`](../audio/using.md#the-players-volume), so the player's volume counts for them too. Set `weather` to 0 when your game plays its own weather.

**Indoors** they are quieter and duller. The engine finds that out from the [colliders](../audio/using.md#acoustics) over the ear, as it does for every wall: in an open hall it is a little duller, and in a closed room a lot. A street between houses still counts as outdoors. Under a roof you also hear the rain drum on it, louder on a low roof than on a high one.

They are heard while the world is played. A menu that pauses the game does not stop them, as [no sound stops then](../audio/using.md#pause). The editor is quiet before Play.

The recordings go into every package. They are from the [BigSoundBank](https://bigsoundbank.com) by Joseph Sardin, given to everyone under CC0, so your game owes no credit for them. Their numbers there are 1290, 0124 and 1293 for the rain, 0154 for the wind, 3115, 3116 and 3180 to 3183 for the thunder, and 2890 for the steps in snow.

## The wind

**Plants.** Give each material of a plant the same **Sway**, its trunk, its branches and its leaves alike, so that its parts stay joined. About 0.04 suits a tree, 0.15 a shrub and 0.8 grass. A plant bends about the origin of its mesh, so that must lie where it stands on the ground. A taller plant leans farther with the same value, and the harder it blows, the farther each one leans and swings: in a hurricane, grass lies low over the ground. The wind knows no walls, so a plant in a room needs a material with Sway 0. What sways may still be a mesh with Movable off, and its shadow sways with it. What hangs does not sway, such as a flag or an awning, as a mesh bends above its foot alone. By its Sway the weather also knows a mesh for a plant, which keeps no rain and no snow off, and on which no deep snow piles up.

**Particles.** The air carries those that have `drag`: the more drag, the sooner they fly as fast as the wind. `ParticleEmitter::wind` is their share of it. Set it to 0 for an effect indoors, as the wind knows no walls. An emitter of leaves gives a gale something to carry.

**The sea** has a wind of its own, in the [waves' settings](../water.md#waves), because its waves were raised by a wind that blew for days. The weather's wind raises no waves, but it changes how the sea looks. The harder it blows, the rougher and the whiter it gets, and in a hurricane most of it is foam. A water whose `foam` is 0 stays without, and so does a pond, which takes no waves.
