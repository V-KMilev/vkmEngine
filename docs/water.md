# Water

Water is a surface that moves, shines and lets things float: a pond, a river, a pool or the sea. Each is an object you place in a scene, and your code can ask where the water is. Read this page before you add water to a game, or before you change how waves are made.

## The ideas

- **A body of water** is an entity with a mesh and a `Water`. The mesh says where the surface is and what shape it has, and the `Water` says how it moves and how deep it reaches.
- **The waves belong to the scene.** The wind makes them, and its speed and direction are in the scene's settings. Each body of water takes a share of them: none for a pond, all for the sea.
- **Swell and ripples.** Long waves move the surface and what floats on it. Short ones are ripples, which only change how the light plays on it.
- **A surge** is one long wave that your code sends across the water.
- **Flow** is how fast a river runs. It carries what floats.
- **A body with `Buoyancy`** floats: a crate, a raft, a boat.
- **Ice** closes still water when the scene's [weather](weather.md) is cold.
- **Everyone sees the same sea.** Gameplay, the picture and every computer in a network game work from the same waves, so a raft lies on the water that is drawn.

## Making water

In the editor, **Create > Water** makes a still pool. **Create > Sea** makes a sheet that takes all the waves, has no bottom, and foams at its crests and at the shore. Then change the two things that describe it:

- **The material** says how the water looks: its color, how rough it is, how strongly it reflects (`ior`), and the light it scatters back (`subsurface`, `subsurfaceColor`).
- **The `Water`** says the rest: its share of the waves (`waves`) and of the ripples, its flow, its depth and its foam.

**Flow** runs along the +U of the mesh's texture coordinates, so the water of a river follows its bends.

**Depth** says how far down the water reaches, and 0 means that it has no bottom. A point below the bottom is under the water and not in it. So a pool on the deck of a ship leaves the cabin below it dry.

**Shape.** Water with waves is drawn on a grid of its own, level across the box around its mesh. So a plane of two triangles is enough for a sea. Water without waves is drawn as its mesh is, so a pond or a river keeps its shape.

**Where it is wet.** The engine reads the shape of the mesh on a grid of cells, at least `WaterSystem::LEAST_CELL` wide, and wider in a very large body. A part of the mesh that is too narrow for a cell is dry, and the log says so.

**In the cold** it freezes over as far as the weather's [`ice`](weather/using.md#the-ice) says. A solid `Collider` on the same entity is its ice, which is there only while the water is closed. `WaterSample::frozen` tells your code how far it is.

## Waves

The scene's waves are its `WaveSettings` (`Environment::waves`), in the editor's **World** row. You set the wind, how far it has blown over open water, and the depth (`WaveShape`). Waves longer than `minWavelength` are the swell, and shorter ones are ripples. `choppiness` makes the crests sharper. Away from `calmCenter`, the waves get lower past `calmRadius` and are gone at `stillRadius`. The [weather's wind](weather/using.md#the-wind) raises no waves.

To send a surge, fill one of the `WaveSettings::MAX_SURGES` entries of `scene().environment().waves.surges` (`WaveSurge`), and move its `center` in each tick. One with a height of 0 is not there. Surges are never saved. The network sends neither them nor a change of the wind, so in a network game every end sets them itself, by `worldTime()`.

## Where the water is

A behavior asks `waterAt(point)`. The answer (`WaterSample`, in `core/frame/water/water_data.h`) says whether the point is in water, and gives the height of the surface there, its normal and its flow. Where waters lie above one another, such as a lake above the sea, the comment on `WaterData::at` says which one answers. This restarts the scene when a player wades in too deep:

```cpp
const glm::vec3 feet = worldPosition();
const WaterSample water = waterAt(feet);
if (water.wet && water.surface - feet.y > 1.5f) restartScene();
```

For the waves alone, ask `scene().state<WaterData>().waves().surface` (`WaveSurface`, with `heightAt` and `normalAt`).

## Floating things

Give a body a `Buoyancy`, and it floats in whatever water it is in. The water sees it as the box around its `Collider`, and lies under it as the plane through the water under the whole box. So a hull rides a swell longer than itself, and lies calmer than waves shorter than itself. The water lifts the box by how much of it is under, turns it to keep up whichever face is nearest up, the wide ones more firmly, and calms its bobbing and rocking toward what the water itself does, so it rides the waves without falling behind them. A floating thing settles by itself: give a body damping only for what it does out of the water. This happens where the body is simulated, which in a network game is mostly the server.

## Limits

- Water with waves casts no shadow, and lies level even when its entity is tilted.
- Reflection probes, the preview of a material, and a skinned mesh show water as an ordinary surface. So does a body past `ObjectDraw::MAX_WATERS`. No water takes baked light.
- Waves are drawn on at most `GLWater::MOST_GRID_CELLS` cells a side. A wider body gets wider cells, so its shortest waves are drawn coarser, and the log says so once. Where only a part of a sea is ever seen, make the water no larger than that.
- Waterline foam reaches `Water::MOST_WATERLINE` at most. It shows at one water level a frame, that of the nearest water that asks for it. What is drawn with cut-out holes (`AlphaMask`), such as foliage, makes none.

## What it talks to

- **[physics](physics.md)** moves the bodies that the water lifted, later in the same tick.
- **[script](script.md)** asks where the water is, and sends surges.
- **[render](render.md)** draws the water from the same waves, on the graphics card.
- **[weather](weather.md)** freezes it over.
- **[net](net.md)** gives the moment of the waves, so each computer has the same sea.

## Go deeper

| To | Read |
|---|---|
| Change how the waves are computed or drawn | [Inside water](water/inside.md) |
| See every field | [Components](reference/components.md#landscape), [waves](reference/settings.md) |
| Give a thing a body that can float | [Physics in a game](physics/using.md) |

## Where the code is

- `src/engine/system/water/` holds the system: `water_system.h` builds the water and floats the bodies.
- `src/engine/core/frame/water/` holds what it makes: `water_data.h` answers where the water is, and `wave_surface.h` the waves. `iced_water.h` says what the cold makes of a water.
- `src/engine/ecs/component/landscape/water.h` is the component, and `src/engine/ecs/component/physics/buoyancy.h` makes a body float.
- `src/engine/ecs/settings/wave_settings.h` holds the waves' settings.
