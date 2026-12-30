# Make a terrain

This recipe makes the ground of an outdoor level in the editor. You shape hills, paint grass and rock on them, and let plants grow. At the end, a few lines of code show how a game digs a hole in it.

You need the materials for the ground, such as grass, sand and rock, and a mesh for each plant. [Importing art](../pipeline/importing.md#bringing-a-file-in) brings them in.

## In the editor

1. **Make it.** Choose **Entity > Create > Terrain**. Flat ground appears, and the **Terrain** window opens. The ground is solid from the start.
2. **Choose the size** under **Grid**. **Size** is in meters a side. **Resolution** is the number of points a side. More points give finer shapes, and cost more to draw and to keep. You may change both later, and the hills and the paint carry over.
3. **Shape it.** Pick **Raise** and drag over the ground. Shift lowers it instead. **Smooth** takes off the edges, and **Flatten** makes room for a house or a road. `[` and `]` change the size of the brush, and **Strength** and **Hardness** how it works.
4. **Paint it.** Under **Paint Layers** there are four layers. Pick one, give it a material, and drag. Use maps of one size for all four, 1024 or 2048 texels a side: the largest sets the size of all, and at 4096 the ground alone takes 683 MiB of video memory. **Tile Size** says how many meters one repeat of the material covers. Everything starts as the first layer, so give that one the material you see most.
5. **Let plants grow.** Under **Plants**, press the plus tile, give the layer a mesh and a material, and drag. Shift thins them out. **Per m2** says how many grow where you painted fully. Let shrubs and trees cast shadows, as they seem to float without one. Grass looks right without. To have the wind bend them, give their materials some **Sway** ([Weather](../weather/using.md#the-wind)).
6. **Try it.** Press Play, with a character in the scene ([Add a character](add-a-character.md)).
7. **Save** with Ctrl+S. The ground is in a `.terrain` file of its own, under `assets/`.

Every stroke is one undo step. Plants that stand far away need coarser versions of their mesh to stay cheap. To make them, put the mesh on any entity and choose a number under **Coarser Copies** on its **Mesh** card ([Levels of detail](../pipeline/importing.md#levels-of-detail)).

## Dig a hole from code

A [behavior](../script.md) on the terrain's entity can use the editor's own brushes. `TerrainBrush` is in `system/terrain/terrain_brush.h`, and what `resources()` gives in `resource/resource_manager.h`. `Ground` is the game's behavior, and `dig` a function you write in it:

```cpp
void Ground::dig(const glm::vec2& at) {
    const TerrainHandle ground = get<Terrain>().terrain;
    TerrainBrush::Dab hole;
    hole.center = at;
    hole.radius = 3.0f;
    const GridRegion dug = TerrainBrush::raise(resources().edit(ground), hole, -1.5f);
    resources().commit(ground, dug);
}
```

`at` is in meters from the middle of the terrain, along its X and Z. `commit` tells the engine which part changed, so that only this part is built again.

[Terrain](../terrain.md) explains what happens behind this, and the limits on plants.
