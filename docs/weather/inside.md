# Inside the weather

This page says how the weather is made and drawn: the clouds, the rain and the snow, the air, and the lightning. Read it before you change one of them. What the weather is stands on [its first page](../weather.md), and what a level sets on [Weather in a level](using.md).

## The clouds

The clouds of the [weather](using.md#the-clouds) lie in one layer, from `Clouds::FOOT` to `Clouds::TOP`. A ray through them takes many steps, too many for each pixel of each frame. So `GLClouds` draws them into a **dome**: a map of the half sphere over the eye. The skybox reads the dome.

- **A dome holds shares and not colors:** how much of the sun's light and of the sky's light comes from the clouds along a ray, and how much of what is behind them shines through. So the clouds redden with the sun in every frame, without a new dome. They take the sunlight of their own height, where the sun sets later than on the ground.
- **A new dome is drawn** once the clouds have drifted `DRIFT_STEP` over the eye, their cover has changed, or the sun has moved by a step. It is drawn in tiles, the pieces of the job `Render/Clouds`, in the backend's lane before the sky's bake. While the clouds rest, it has none.
- **Two domes are shown,** the new one fading in over the old for a second. A clear sky has no dome and fades in and out like one, so no cloud comes or goes in a single frame. Each dome is read where its clouds have drifted to since it was drawn, so they move in every frame.
- **One pattern says where clouds stand** (`cloudOver` in `shaders/opengl/include/clouds.glsl`). The domes are drawn from it, and a directional light reads it for the shade at a point (`cloudShade`), so a shadow lies under its cloud, and it fades with the domes (`ShownClouds`), so the sun goes out no faster than the sky closes. The pattern's map holds a slice of the clouds' body too, so that the shadow has the cloud's shape.
- **The sky's light is baked with the newest dome in it,** and again when one is shown that lights the world otherwise by what an eye can tell (`GLClouds::lights`): the clouds have drifted `LIGHT_STEP`, or their cover, the sun or the rain that darkens them (`Clouds::dark`) has changed. A closed cover lights the world as a whole, and not by the banks that stand overhead, so one does it as the next while it rains as hard. The glare round a low sun is in it as the drawn sky shows it: past the far banks, and not in the rain.
- **What sees no single cloud** takes the mean of their shade (`Clouds::sunlight`): the captures, through `LightData::captureShare`, in steps, so that they are lit again a few times on the way to another weather.
- **A closed cover** has no gaps to give it a shape, so banks and heaps hang from its foot (`hangs` in `shaders/opengl/offline/clouds/dome/compute.shader`), and it is darker where it is thick. Its light is grayer than a clear sky's (`glowUnderCover` in `shaders/opengl/include/atmosphere.glsl`). It lights the haze and the air under it evenly (`underCover`, in the same file), as the sun does not reach them. None of the sun's own light comes through it (`Clouds::shade`), so the shadows of what moves are not drawn and no pixel reads the sun's shadow. The sun's layers are kept up all the same, or they would all be drawn in the frame that the sky opens.

The noise that the clouds are made of is drawn by the same job as clouds come to a clear sky, and let go of once the sky is clear again.

## The rain and the snow

The [rain](using.md#the-rain) and the [snow](using.md#the-snow) keep nothing from frame to frame but two maps, one of what lies open and one of [the ground under it all](#deep-snow), and where snow lies deep those of its surface.

- **The map of what lies open** is one more layer of `GLSunLayerCache`, `OPEN_SKY_LAYER`, for a light straight above: the heights of what is fixed, but for what sways, in a square round the eye. As the eye walks, only the strip it uncovers is drawn. While something that may move is near, it is drawn over a copy of that map, again only when it has moved (`GLShadowAtlas::beginMovers`), and the copy is read instead. `shaders/opengl/include/open_sky.glsl` reads it: whether a place lies open (`openToSky`), and what stands highest over it (`topAt`). Past its edge everything lies open.
- **The drops and the flakes** (`GLWeatherPass`) lie in three boxes round the eye, small to large. In the two near ones each is a streak by itself, and in the far one a card with many streaks on it. The place of each follows from its number and the time, so none is stored or moved. One that would be thinner than a pixel is drawn a pixel wide and fainter, and so are the droplets of a splash. Both come in four sizes, of which the large ones fall faster, and both are blurred close to the eye. The drops fall in clumps too. A gust brings more of what falls, and a lull less.
- **Harder rain has more drops and larger ones** (Marshall and Palmer 1948), and a drizzle has small ones alone. In light weather there are fewer cards, and fewer streaks on each, so that no card shows as a swarm.
- **Each is lit and fogged where it is,** in the vertex program: a streak at its middle, and a card at its corners. A streak too faint to be seen is left out before that. One that is darker than the glow in the air behind it hides less of that glow, or a flake would be a black speck before a lamp.
- **What falls is two streams.** Half of it is driven by the wind. The other half falls steeper, in the eddies among houses and trees, so the lee of a wall is thin and not empty.
- **Nothing falls behind or under what stands in its way.** Each frame, `shaders/opengl/scene/weather/shelter` lays a map along the wind and works out for each place, and for each stream, the height under which nothing of it can be: the highest shadow that anything upwind casts there. The heights are those of the map of what lies open, with all that moves. Each drop, flake and splash asks that map once. A card asks it at each pixel of its streaks, as it is some meters wide.
- **The splashes and the drips** are drawn by the same pass. A splash stands up a tenth of a second where a drop lands, on still water too. The map holds only what casts a shadow, so the pass takes the waters from a list of its own (`GLLevelWaters`). Past the box they lie in, the ground and the water turn paler by their share of it (`frothAt` in `shaders/opengl/include/wet.glsl`). A drip starts where the map drops by a meter or more, which is the edge of a roof. The stronger the wind, the fewer there are.
- **What is wet or white** (`shaders/opengl/include/weathered.glsl`) is worked out in the forward programs, after the decals, so a decal gets wet with its wall. What stands out gets wet last and dries first. Two maps say what lies open. The one from above the eye knows what moves too, but at the foot of a wall it holds the wall's top. [The map of deep snow](#deep-snow) knows where that wall ends, and how far in under a cover the wind brings the rain and the snow (`rainReaches` in `shaders/opengl/include/wet.glsl`). A scene that is dry and bare skips it.
- **Snow is laid by its thickness.** Two sizes of heaps and the relief of the material say where it lies first, and the same heaps give it a surface of its own once it lies. That surface fades in over the whitened ground between one centimeter and two, and out again in a thaw (`GLSnow::follow`). How much of it is blown in under a cover is said by [the map of deep snow](#deep-snow).
- **Rings** of uneven strength run over water that is never still in the rain, puddles and the sea alike (`shaders/opengl/include/rain_rings.glsl`). No picture shows a wave narrower than two pixels, so farther off a ring is drawn wider and flatter. The small waves show farther out still. What is too fine for a pixel widens the light of the lamps on the water instead. So a lamp's light in a puddle far off is a soft glow and not a hard spot. Still water spreads it a little too, but the sun glints in it.
- **Wet ground mirrors what is near** through the screen-space reflections. It fills much of the picture, so its rays are traced apart, one for each two by two pixels (`onFilm` in `shaders/opengl/light/reflection/scene_read.glsl`). That does not show, as such ground is flat and its reflection blurred. A surface that is not level keeps its ray a pixel.
- **A light lies in the wet as a streak.** Seen at a slant, a rough mirror blurs along the way to the viewer and hardly across it. So each pixel of wet ground takes in what the rays of the pixels along that way met, in a small pass of its own (`shaders/opengl/light/reflection/streak`), and the resolve blends it over the pixels between. For the same reason a house ends softly in its mirror. Where such a ray ends in the open sky, the streak takes the sky that the environment's light was baked from, so nothing in front of the sky leaves an edge in the wet.
- **What the picture hides from a mirror** is guessed. A ray that ends behind something, such as the crown of a tree, takes what it passed first, most often the wall beside it. So does one that goes in at an open door and ends behind the wall over it. The sky would shine through there. A ray that soon comes out again only passed behind something thin, such as a post, and goes on. One that passed nothing but the sky met nothing, and not the lamp that it went behind: the sky and the probes show there. Wet ground takes the sky from the picture itself, where that shows it, as the light of the environment is dimmed by the houses that the ray went past.

### The air

**Fog, rain, snow and what a gale tears off the ground are one air** (`WeatherData::haze`), which takes a share of the light over each meter. `shaders/opengl/include/weather_air.glsl` says how thick it is at a place: thicker in a gust, in veils in a strong wind, in low streams over the ground where loose snow or spray blows, and none under a roof but what `fogIndoors` lets in.

- **The [fog volume](../render/inside.md#fog) holds it,** so the sky and each lamp light it. The sky behind it is closed by it too. But the haze of a rain is mostly the spray that it beats up, so it thins with the height over the eye and the clouds show over it (`hazeLeft`). Snow is as thick up to the clouds.
- **How far one sees** comes from what was measured in fog, rain and blowing snow. The constants are in `src/engine/core/frame/weather/weather_data.cpp`.

### Deep snow

**What it lies on is a map of its own** (`GLSnowGround`), seen from above round the eye. It holds two heights for each place: the top, and the ground under what covers it. So snow lies on an awning, and is blown in under it. The map is kept while the ground is wet too, for the rain that is driven in. The map is drawn in tiles, the nearest first, by the job `Render/Snow`, and a tile is drawn again when something on it changed. Where the eye leaps to another place, the tiles round it are drawn at once.

- **Whatever stands still is ground,** whether or not it may move or casts a shadow. It counts after two seconds. Once it has moved on from its place it keeps the snow off, as a door does, but carries none, or a cap of the whole winter's would jump onto a cart whenever that halts. Figures, what sways, water and what only shines never count.
- **A wall keeps snow out.** What fills its place down to the ground is a wall, and so is a high pane that is thinner than a place of the map. Under a cover without walls the snow thins out the farther in it is (`SNOW_BLOWN`).
- **What is narrow carries none,** such as a post or a rail, and what is steep holds less, down to none from `SNOW_STEEP` on. Snow goes over a small gap between two things that stand about as high, such as the slats of a table.

**Its surface** (`GLSnow`) is four rings of cells round the eye, each twice as coarse as the one inside it. The compute programs in `shaders/opengl/scene/weather/snow/` work it out from that map: `heights` how high it stands at each corner, `knots` which corners hang together and where it ends between two that do not, and `cells` what is drawn of each cell. It follows from the ground alone, so it stands still as the eye walks. A ring is worked out again only when it has moved, or when the depth, the ground or a water has changed. It takes no baked light, as nothing that moves does.

- **It slides down** from what is high onto the snow beside it, until it stands no steeper than `SNOW_STEEP`. Under a cover it slides onto what was blown in there alone, so none goes through a wall. It slopes down to water.
- **It ends in a round rim** at the edge of what it lies on, and not at the side of a cell. A cell can have three surfaces over each other, as on the street, on a table and on the awning over both. Those on top come first, so what is left out where there are more lies under another one.
- **It is drawn without a vertex buffer.** Each frame, `look` lists the cells that the camera may see, and those with an edge or a track are cut in 4 by 4. `shaders/opengl/include/snow_surface.glsl` places each vertex, for the depth prepass and the forward pass alike.
- **Where it is thin,** or past the rings, `snow.glsl` paints it on what it covers.

**The tracks** (`GLSnowTracks`) are a map from above that is kept from frame to frame. Whatever moves and casts a shadow is drawn into it, and the depth test keeps the deepest, so each thing leaves its own shape and nothing says what it is. It keeps how high each track was pressed too, so one on a bridge does not show on the ground under it. Near the eye the surface is pressed in, and farther off a track is shading alone.

- **A step and a swing.** Under what a skeleton moves, the snow gives way slowly at first and then faster. So a foot that stands leaves a print, and one that swings by leaves hardly a mark.
- **Snow fills them** by a count that rises with the snowfall and the wind. Each track remembers the count at which it was pressed, so nothing is drawn to fill one.
- **The map wraps.** As the eye walks, only the strip it uncovers is emptied.

## The lightning

A flash lasts for a few frames, so nothing is drawn anew, baked or loaded for one. It is light that is added where the sky's own is (`shaders/opengl/include/flash.glsl`).

- **The strikes** follow from the world's clock (`Lightning::at`). `GLWeather` gives the shaders the way to the strike, how bright it is, and which bolt it has.
- **Who gets the light:** a fixed surface by the share of the sky that its lightmap holds, and anything else by [the map of what lies open](#the-rain-and-the-snow), or by its probe where that sees more. So a scene that has lightning keeps that map in dry weather too.
- **It casts no shadow,** as the whole of the clouds glows. The side that faces the strike gets more, and what faces down gets none.
- **The clouds** glow round the strike in the sky's own program (`flashIn` in `shaders/opengl/include/cloudy_sky.glsl`).
- **The bolt** (`shaders/opengl/scene/skybox/bolt.glsl`) is a jagged line with forks, in a plane that stands at the strike and faces the eye. The sky draws it, so everything in the scene stands before it. Rain takes little of its light, so in a storm it is seen farther off than anything else. Fog takes as much of it as of all other light.
- **Probes and the sky's baked light** never show a flash.

## Key files

- `src/engine/system/weather/` - `WeatherSystem`, which follows what is asked for, its events, and `weatherAt`, the weather at one place
- `src/engine/core/frame/weather/` - `WeatherData`, the weather of the moment, with its `Clouds`, `Lightning` and `Wind`, and `Falling`, how rain and snow fall
- `src/engine/ecs/settings/` - `WeatherSettings`, `WeatherCourse`, which is one change from one weather to the next, `WeatherChances` and `WeatherGround`
- `src/backend/opengl/frame/gl_weather.h` - `GLWeather`, what the shaders read of all this
- `src/backend/opengl/offline/gl_clouds.h`, `shaders/opengl/offline/clouds/` - the clouds. `shaders/opengl/include/clouds.glsl` says where they stand, for the sky and for the shade alike
- `src/backend/opengl/pass/scene/gl_weather_pass.h`, `shaders/opengl/scene/weather/` - the drops, the flakes, the splashes and the drips
- `src/backend/opengl/frame/snow/` - the deep snow and its tracks
- `src/backend/opengl/frame/water/gl_level_waters.h` - the still waters near the eye, which drops splash on and snow sinks into
- `shaders/opengl/include/weathered.glsl` - lays the weather on a surface: `wet.glsl` beside it wets it, `rain_rings.glsl` draws the rings, and `snow.glsl` covers it
- `shaders/opengl/include/weather_air.glsl` - what the weather has in the air
- `shaders/opengl/include/flash.glsl` - the light of a flash; `shaders/opengl/scene/skybox/bolt.glsl` - the bolt
- `shaders/opengl/include/wind.glsl` - bends what sways, and states the gusts of `wind.cpp` again. A test holds the two together
