# Light a scene

This recipe takes a level from the first sun to light that looks right indoors. Each step is done in the editor, and builds on the one before. Stop as soon as the picture is good enough, because each step after the second costs something.

## Outdoors

1. **Place the sun.** Click the **World** row at the top of the Hierarchy. In its sky, set **Sun Elevation** and **Sun Azimuth**. The sky, the light and the air change together. The scene needs one **Directional Light**: without it, nothing is in direct sunlight and the sun casts no shadow. A new scene has one. Set the color and the strength of the sun here too, and not on the light, because a procedural sky writes them.
2. **Set the exposure** in **Window > Render Settings**, until the sunlit ground looks right. Change the strength of a light only to compare it with another light.
3. **Let the air show,** if the level is large: raise **Fog** slowly, on the **Weather** card of the World. A cave or a hall has none of it until you raise **Fog Indoors** too, under **More**.

## Indoors

4. **Add lamps,** with **Entity > Create > Point Light** or **Spot Light**. A new one hangs 2 m above the floor that you look at, and lights it as the default sun does at noon. Under a ceiling too low for that, it hangs halfway up to it, and is as much weaker, so the floor is no brighter. A spot shines straight down until you turn it. Give each its color, its **Intensity**, and a **Radius** as far as its light should reach. Keep shadows for the few that need them.
5. **Add a reflection probe to each room.** First turn **Movable** off on the walls, the floor and the furniture (under **More** on the **Mesh** card), as a probe pictures only what never moves. Then let its box reach to the middle of the walls, the floor and the ceiling, and leave its **Falloff** at 0. A floor and a window now reflect the room, and not the sky.
6. **Add one irradiance volume** for the rooms that you see. It holds the light that bounces from the walls. Let its box reach to the middle of them, and keep its **Blend Distance** under half a wall's thickness, or the walls take light from the sky. Keep its **Spacing** under the width of the smallest room, so that each room has probes of its own. Light now reaches the corners, and a closed room is dark, even beside a lit one. The volume may hold the yard around the house too, as its light goes through no wall. With a probe and no volume a closed room glows, as if its walls stood under the open sky.

Probes and volumes take their pictures by themselves, a little in each frame, so wait a moment after you move one.

## When it costs too much

7. **Bake what never moves.** Set **Shadows** of a fixed lamp or of the sun to **Baked**. The floor then keeps the shadow of the house, and only what moves is drawn into a shadow again in each frame. Turn **Movable** off on the meshes it falls on. The editor then [makes the coordinates](../pipeline/importing.md#lightmap-coordinates) that they need. At most four baked lights reach one place.

## When it looks wrong

| You see | Look at |
|---|---|
| Nothing but black | The exposure, then whether the lamp points where you think: a light shines along its own -Z |
| A wall lit by a lamp behind it | The lamp's **Shadows**: they are off, or more lamps cast shadows than fit ([the limits](../render/lighting.md#lights)) |
| A room lit by the lamp next door, in its corners or its reflections | That lamp's **Shadows**, which are off |
| A closed room that glows | It has a reflection probe and no irradiance volume (step 6), or its walls still have **Movable** on (step 5) |
| The sky in the reflection of a room | The probe's box, which must reach into the walls and the floor, and its **Falloff**, which must be 0 in a closed room (step 5) |
| A wall or a table is missing in a reflection | Its **Movable**, which must be off: a probe pictures only what never moves |
| Light on a ceiling that nothing lights | The volume's box, or its **Blend Distance** (step 6) |
| A light's color comes back after you change it | It is the sun, and the sky drives it: change the World |

[Lighting a scene](../render/lighting.md) explains every field, and how the pieces work together.
