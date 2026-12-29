# Inside water

This page is for anyone who changes how water is computed or drawn. The waves are worked out twice, on the processor for the gameplay and on the graphics card for the picture, and both must give the same answer. Read [Water](../water.md) first.

## One sea, stated twice

**The graphics card** works the swell out in each frame that draws water with waves, into `SSBO_SWELL` (`GLWater`). **The processor** works out the same grids for the same moment only when something asks: a body that floats, or a query (`SwellMoment`).

They agree because both follow the same steps. The transform is in `shaders/opengl/scene/water/wave_fft.glsl`, which the ripples use too, and in `core/frame/water/swell.cpp`. Between the points of a grid both read it alike (`swellCorners` in `shaders/opengl/include/waves.glsl`). So what floats rides the water that is drawn.

**The grids repeat.** The swell lies on up to `MAX_SWELL_CASCADES` of them, and the largest repeats every `WaveShape::maxWavelength`. When one grid can hold all the waves, there is only that one. It then repeats as far apart as it can while still showing the waves of `minWavelength`.

**When it is made.** `WaterSystem` makes the swell again (`Swell`) only when a setting that shapes it changes. A tick that floats something starts to compute the next tick's swell on a worker, so that it is ready in time, and keeps its own for the next tick, which measures how the water under a body turned and rose since. The grid of heights that a body of water is read from (`WaterBody`) is made again when the entity's mesh, rotation or scale changes, and a move takes it along.

## Drawing it

Water has programs of its own, and only they read the waves. `shaders/opengl/scene/forward/prepass/water` writes the depth and `shaders/opengl/scene/forward/water` the color. Both must put each vertex in exactly the same place, or the depth test (`GLDepth::EYE_TEST_EQUAL`) would fail. So both use the same code:

- `shaders/opengl/include/water_grid.glsl` places the vertices. Water with waves gets a grid made from `gl_VertexID`, without a vertex buffer, of at most `GLWater::MOST_GRID_CELLS` cells a side. A wider water gets wider cells. Other water uses the vertices of its mesh.
- `shaders/opengl/include/waves.glsl` moves them by the waves.

Each pixel then takes its share of the ripples and of the foam (`waterShade`), and scatters the water's color (`waterScatter`). Both are in `shaders/opengl/scene/forward/water/water.glsl`.

**Ice** is laid on the water by the same programs (`shaders/opengl/scene/forward/water/ice.glsl`). The engine hands them each water as the cold has left it (`IcedWater`): its waves, ripples, flow and foam die down as it closes, on the processor, so that what floats and what is drawn still agree. The cracks are upright sheets between plates. The ray of the eye meets each of them once, so their depth costs no steps.

**What the graphics card holds** is all in `GLWater`: the waves' settings, the values of each water, the swell, the ripples, the shore and the grids. Its work is the first pass of a frame ([the passes](../render/inside.md#the-passes)):

1. Find what water the frame draws. A frame without water sends the waves' values and does nothing more.
2. Compute the swell.
3. Draw the ripples into three fields that repeat.
4. Draw the shore, seen from above: how far each point ahead of the eye is from whatever breaks the water. It is drawn at one level a frame, that of the nearest drawn water with a waterline.

The swell is computed while a drawn water has waves, the ripples are drawn while any water is drawn and the wind makes ripples, and the shore while a drawn water has a waterline. At a high frame rate not every frame draws the last two: a field of ripples is drawn at most `FIELD_RATE` times a second, and the shore `CAPTURE_RATE` times (`GLWater`). The cull makes a water's box larger by its share of `WaveSurface::maxDisplacement`, so that no wave is cut off.

## Key files

- `src/engine/core/frame/water/wave_frame.h` - `WaveFrame`, the waves at the moment
- `src/engine/core/frame/water/iced_water.h` - `IcedWater`, a water as the cold has left it, and `collidesNow`, whether its ice is there
- `src/engine/core/frame/water/wave_spectrum.h`, `swell.h`, `ripples.h` - the spectrum, `Swell`, `SwellMoment`, `Ripples`
- `src/engine/system/water/water_system.h` - `WaterSystem`
- `src/backend/opengl/frame/water/gl_water.h` - `GLWater`
- `src/backend/opengl/pass/scene/gl_water_pass.h` - `GLWaterPass`
- `shaders/opengl/include/waves.glsl`, `water_grid.glsl`, `shaders/opengl/scene/water/ripples/ripples.glsl` - the same on the graphics card
