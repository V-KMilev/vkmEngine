# Weather in a level


## The clouds

`clouds` says how much of the sky they cover: 0 is a clear sky, 0.5 leaves large gaps for the sun, and 1 is one closed, gray layer. They need the procedural sky (`SkySettings::procedural`), as an image of a sky has its own clouds in it, and keeps its sun in the rain and in the fog.

- **They drift** with the wind, faster than it blows on the ground, and slowly on a still day too. They change their shape on the way.
- **They light up in the sun's color,** red in the evening, and faint in the moon's at night.
- **Their shadows** have the shapes of the clouds, and move over the ground, the water, the smoke and the fog. Under a closed cover nothing outdoors casts a shadow of the sun.
- **The light of the sky** follows them: the shade is bluer under a clear sky and gray under a closed one, and so is the haze in the distance.

They cost a frame little, as the sky is not drawn anew in each: see [how the clouds are drawn](inside.md#the-clouds).

## The rain

`rain` says how hard it rains, from 0 to a downpour at 1. A shower brings its clouds with it: from 0.15 on, the sky is closed, whatever `clouds` says.

- **The drops** slant with the wind and shine in the light of the lamps near them. A drizzle at 0.1 is a few fine ones. The harder it rains, the more there are and the larger they get.
- **They splash** where they land, on a pond as on the ground, and draw rings on the water.
- **A roof keeps them off.** Fewer fall close behind a house, on the side away from the wind, but the ground there gets as wet as any. The ground under a roof stays dry, but for what a strong wind drives in at its edge, by about a meter and a half at the most. This holds for whatever casts a shadow, but not for figures and plants, nor for a mesh whose **Cast Shadows** is off. A cart that rolls over a wet street leaves it wet, and a floor under a roof of its own stays dry as it goes, as in a wagon.
- **Roofs drip** from their edges while they are wet, and for a while after the rain. So do awnings and ledges, and no trees. In a strong wind fewer do, and in a hurricane none, as it tears the water off first.
- **Wet ground** is darker and smoother, the more so the rougher it was. A wall gets less wet than the ground, and grass, soil and leaves less than stone.
- **Puddles** fill the joints and the hollows of level ground first and then stand over it. They mirror the lamps, and at High and Max quality the houses and the sky between them too, and rings run over them while it rains.
- **It takes its time.** The ground is wet after some seconds, and its puddles fill in a minute or two. After the rain the ground dries in patches, its high places first, and the puddles last some minutes. A scene that begins in rain begins wet.

Wet ground is a matter of the picture alone: nothing slips on it.

## The wind

**Plants.** Give each material of a plant the same **Sway**, its trunk, its branches and its leaves alike, so that its parts stay joined. About 0.04 suits a tree, 0.15 a shrub and 0.8 grass. A plant bends about the origin of its mesh, so that must lie where it stands on the ground. A taller plant leans farther with the same value, and the harder it blows, the farther each one leans and swings: in a hurricane, grass lies low over the ground. The wind knows no walls, so a plant in a room needs a material with Sway 0. What sways may still be a mesh with Movable off, and its shadow sways with it. What hangs does not sway, such as a flag or an awning, as a mesh bends above its foot alone. By its Sway the weather also knows a mesh for a plant, which keeps no rain and no snow off, and on which no deep snow piles up.

**Particles.** The air carries those that have `drag`: the more drag, the sooner they fly as fast as the wind. `ParticleEmitter::wind` is their share of it. Set it to 0 for an effect indoors, as the wind knows no walls. An emitter of leaves gives a gale something to carry.
