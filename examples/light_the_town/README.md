# Light the Town

One player, third person, two levels. At dusk you light the six lamps of a town square, and its gate opens onto the harbor, where four more wait in the dark, the lighthouse last. You carry the flame on a pole, and it burns down. Every lamp you light relights it, so the order you take them in is the game. The clock runs from the square to the harbor's last lamp, and your best time, its medal and the lanterns you found are kept.

```sh
vkm new town -t light_the_town   # your own copy of the example
cd town
vkm run                          # build, cook and play
vkm edit                         # or open it in the editor
```

In the engine's source tree, `./tools/vkm run examples/light_the_town` plays it where it is.

## Playing it

W A S D or the arrows jog, Left Shift held sprints, Space jumps, and E lights the lamp in reach. The mouse turns the camera. Escape pauses, and goes back from a menu.

- **The flame** burns for 25 seconds, twice as fast at a sprint. Near any lit lamp or lantern, or the brazier at each level's start, it is full again. Once it is out, no lamp lights until you relight it at a lit one. The meter at the bottom left reads it, and pulses red under 5 seconds.
- **Lanterns** are lamps you may leave: five in the square, four in the harbor. Each one lit is one more place to relight, and the end screen counts them.
- **Medals:** each level has a gold, a silver and a bronze time. A run of the town takes the lower of its two levels' medals.
- **The wind** blows in gusts at the harbor. WIND shows as one comes, and you hear it rise before it blows. In the open a gust takes 4 seconds of flame. Behind a wall, a shed or a stack of crates toward the sea, the flame is in the lee.
- **The storm** waits over the sea. Each lamp you light at the harbor brings it nearer: its clouds and its lightning first, and then its rain.
- **The ghost** is your best run of the level, run again beside you. After each lamp the split under the clock says how far ahead of that best you are, in green, or behind it, in red. SETTINGS turns the ghost off.

LEVELS plays one level alone, or the whole town. Each keeps its own best.

This page walks through all of `src/`, in the order you would write it. [Scripting](../../docs/script/using.md) is the reference for behaviors.

## The project

`project.json` names the game, its icon, the scene it opens on, its actions and its loading screen. `CMakeLists.txt` compiles every `.cpp` under `src/` into the gameplay module, which every host loads. `src/module.cpp` is the module's entry and nothing more, as each behavior registers itself through its `VKM_BEHAVIOR` block:

<!-- snippet: src/module.cpp -->
```cpp
#include "system/script/behavior_api.h"

VKM_GAME_MODULE()
```

`system/script/behavior_api.h` brings what every behavior uses, and a file includes the header of each component it names besides. `src/town.h` holds what the files share: the events, the medals, and the words that the HUD and the menus both write.

More in [the gameplay module](../../docs/script/using.md#the-gameplay-module) and [a project](../../docs/io/using.md#a-project).

## The input

The code reads actions by name, never keys. Each action is listed once in `project.json`, so a player can rebind it; an axis is keys of opposite scale, so D and A cancel:

<!-- snippet: project.json -->
```json
"Move/Right": [
  "D",
  "Right",
  {
    "bind": "A",
    "scale": -1.0
  },
  {
    "bind": "Left",
    "scale": -1.0
  }
],
```

More in [listing actions](../../docs/input.md#listing-actions).

## The scenes

`scenes/square.json` is the first level and `scenes/harbor.json` the second. Much of what is in them needs no code. The ground is a terrain and the sea a `Water`; the crates, the ship and the buoys float by a `Buoyancy`; and the camera follows the player by a `FollowCamera`, whose `target` is the player's entity. It has no `lookAction`, so once the HUD hides the cursor the mouse alone turns it, and its `glide` takes it from where it stands to behind the player over a second as play starts:

<!-- snippet: scenes/square.json -->
```json
"FollowCamera": {
  "distance": 4.5,
  "glide": 1.0,
  "height": 1.5,
  "lookAction": "",
  "maxPitch": 1.0471976,
  "minPitch": -1.2217305,
  "sensitivity": 0.0035,
  "target": 116
},
```

What both levels use is a prefab in `prefabs/`: the lamp, the lantern, the brazier, the crate, the player and its ghost, the houses, and `prefabs/screens.json`, which holds the HUD and every menu. A change to a prefab reaches every copy of it. Each level adds its own: the square its fountain, cafe, market stall, balcony stair and gate, the harbor its boats, boathouse, pier and lighthouse.

The sounds need no code either. The dusk, the surf, the fountain, the brazier and the creaking ropes are `AudioSource`s that loop from the start, each where it is heard or, for the dusk, everywhere.

Neither does the weather. Each scene asks for its own in the editor's **World** row: broken clouds over a still square, and more of them at the harbor, with a wind from the sea. The trees, the shrubs, the flowers and the grass bend in it by their materials' `sway`, smoke drifts with it, and the wind is heard.

More in [prefabs](../../docs/io/using.md#prefabs), [the weather](../../docs/weather.md), [cameras](../../docs/render/using.md#cameras), [floating things](../../docs/water.md#floating-things) and [the editor](../../docs/editor/using.md).

## The lamp

`Lamp` (`src/lamp.h`) rides the root of `prefabs/lamp.json`, `prefabs/lantern.json` and `prefabs/brazier.json`. Its `kind` says which it is: a lamp the level must light, a lantern it may, or the brazier, lit from the start. A lamp holds both of its looks: a cold `Bulb`, and a `Lit` part authored `Hidden`, holding the glowing bulb, the light, a flame, a burst of sparks and the sound of its lighting, set to play on start. Lighting it swaps the two; a lantern has no cold bulb, so it only shows its `Lit`. Showing `Lit` starts its flame, fires its burst and plays its sound, so the effects are made in the prefab, not in code:

<!-- snippet: src/lamp.cpp -->
```cpp
void Lamp::light() {
    if (lit()) return;
    burn();
    events().emit(LampLit{entity()});
}

void Lamp::burn() {
    m_lit = true;
    if (Light* bulb = tryGet<Light>(findPartWith<Light>())) {
        m_full          = bulb->intensity;
        bulb->intensity = 0.0f;
    }
    if (kind == LampKind::Lamp) setHidden(findPart("Bulb"), true);
    setHidden(findPart("Lit"), false);
}
```

The light starts dark, and `onUpdate` brings it up to the intensity it was authored with over `fade` seconds. `kind` and `fade` are fields: the reflect block under the class lists them, so the editor shows them and the scene saves them. The editor shows an enum as a choice of the names `VKM_ENUM_NAMES` gives its values. The harbor's lighthouse is a `Lamp` of its own that takes 2.5 seconds where a street lamp takes 1.5:

<!-- snippet: src/lamp.h -->
```cpp
VKM_BEHAVIOR(::Town::Lamp)
    VKM_F(kind, "A lamp ends the level once every one is lit; a lantern is found; a brazier burns from the start")
    VKM_F(fade, 0.0f, 10.0f, "Seconds the light takes to come up")
VKM_REFLECT_END()
```

`LampLit` (`src/town.h`) is a plain struct, as any struct is an event. `emit` runs its listeners at once, so the round counts the lamp in the same tick.

More in [hiding](../../docs/ecs/hierarchy.md#hiding), [fields](../../docs/script/using.md#fields) and [events](../../docs/core/events.md#using-it).

## The lamplighter

`Walker` (`src/walker.h`) rides the root of `prefabs/player.json`, a `CharacterController` with its capsule and body. It does not move the body: it writes what the player wants, and the controller's system walks it there, sliding along walls and climbing steps. It writes it in `onFixedUpdate`, where `pressed`, `held` and `axis` read the tick's input, and `alongView` turns the keys to where the camera looks:

<!-- snippet: src/walker.cpp -->
```cpp
facing                = alongView(axis("Move/Right"), axis("Move/Forward"));
m_sprinting           = Math::hasDirection(facing) && held("Run");
controller->moveInput = facing * (m_sprinting ? sprintSpeed : jogSpeed);
if (pressed("Jump")) controller->jumpRequested = true;
```

E with a lamp in reach lifts the pole. The walker stands, faces the lamp, plays `reachClip`, and lights the lamp at the top of the lift, but never while the `Flame` beside it is out:

<!-- snippet: src/walker.cpp -->
```cpp
const Flame* flame = findBehavior<Flame>();
if (Lamp* lamp = pressed("Use") && flame && flame->left() > 0.0f ? lampInReach() : nullptr) {
    m_lamp      = lamp->entity();
    m_lifting   = liftTime;
    m_sprinting = false;
    playAnimation(reachClip, liftTime * 0.5f, AnimationEnd::Hold);
}
```

`lampInReach` is the nearest unlit lamp within `reach` of the feet, found by `forEachBehavior<Lamp>`, and only while on the ground, so a raised lamp is lit from the landing it stands on. The HUD asks it too, for its prompt.

The body turns toward where it goes and plays its clips by the speed the controller measured it moving at, `measuredSpeed`. The `Animator` on its rig lists idle, walk, jog and sprint by speed (`speedClips`), so `playBySpeed` picks the clip, fades to it and paces it, and the feet keep to the ground. A step up a curb or down one is walked. Jumping, or falling farther than a step it could climb (`airborne`), it loops the air clip until it lands:

<!-- snippet: src/walker.cpp -->
```cpp
if (controller->airborne) playAnimation(jumpClip);
else if (m_lifting <= 0.0f) playBySpeed(controller->measuredSpeed);
```

Its steps and landings need no code. The player carries `Footsteps`, and each ground a `GroundSound` with its step and its landing: the paving, the curbs and the stairs stone, the pier and the crates wood, the beach sand. One on a parent speaks for all below it, so the whole pier has one. The footsteps are markers on the walk, jog and sprint clips. A model file carries none, so they are written in `assets/character/walk.glb.import` and the files beside it.

Wading into the sea, the walker asks `waterAt` how deep its feet are. Past a body's height it puts the player back where it started, with a teleport:

<!-- snippet: src/walker.cpp -->
```cpp
const glm::vec3   feet = worldPosition();
const WaterSample sea  = waterAt(feet);
if (sea.wet && sea.surface - feet.y > DEEP) {
    teleport(m_start);
    return;
}
```

More in [the character controller](../../docs/physics/using.md#the-character-controller), [input on the tick](../../docs/input.md#on-the-tick), [choosing a clip by speed](../../docs/animation/using.md#choosing-a-clip-by-speed), [footsteps](../../docs/audio/using.md#footsteps) and [where the water is](../../docs/water.md#where-the-water-is).

## The pole

The pole hangs from the right hand by a `BoneSocket` on the rig's `hand_r` bone, so it goes where the hand goes. The run clips swing that arm, so the walker holds it over them by `Animator::adjust`, a turn for the upper arm and one for the forearm. On start it aims both bones twice, first to carry the pole and then to lift it, and the lift's `weight` says how far each goes from the one to the other as the pole goes up and comes down:

<!-- snippet: src/walker.cpp -->
```cpp
    animator->adjust = {
        BoneAdjust::aimed(*rig, upper, forearm, carryUpperArm),
        BoneAdjust::aimed(*rig, upper, forearm, liftedArm),
        BoneAdjust::aimed(*rig, forearm, hand, carryForearm),
        BoneAdjust::aimed(*rig, forearm, hand, liftedArm),
    };
```

The directions are in the rig's axes and replace the clip's turn, so the arm points the same way at a jog as standing still.

More in [moving a single bone](../../docs/animation/using.md#moving-a-single-bone) and [bone sockets](../../docs/animation/using.md#bone-sockets).

## The flame

`Flame` (`src/flame.h`) rides the player beside the walker. It burns down from `seconds`, `sprintBurn` times as fast at a sprint, and is full again in reach of any lit lamp:

<!-- snippet: src/flame.cpp -->
```cpp
bool nearLit = false;
forEachBehavior<Lamp>([&](EntityId id, const Lamp& lamp) {
    nearLit = nearLit || (lamp.lit() && walker->inReach(id));
});
const float burn = (walker->sprinting() ? sprintBurn : 1.0f) + (gust ? wind->cost / wind->length : 0.0f);
m_left = nearLit ? seconds : std::max(m_left - burn * dt, 0.0f);
```

It is seen in the world before it is read on the HUD. The pole's `Fire` holds a `Light` and a `ParticleEmitter` of flames. The light is the game's one lamp whose shadows are `Live`, so everything the player passes throws one that turns as they walk. The flames are soft discs that overlap. Each one stays where it was born and rises, and the faster the pole moves, the more of them it leaves (`ratePerMeter`), so even the swing at a lamp draws one flame. On start the flame keeps what the prefab authored there. Each tick it scales both down as it burns, and reddens the light toward `ember`, so a full flame is the prefab's:

<!-- snippet: src/flame.cpp -->
```cpp
const float share = m_left / seconds;
const float scale = out ? 0.0f : glm::mix(dying, 1.0f, share);
if (Light* light = tryGet<Light>(fire)) {
    light->intensity = m_intensity * scale;
    light->color     = glm::mix(ember, m_color, share);
}
```

As it goes out it stops emitting, fires a burst of its `Smoke` part and plays `fizzle`; lit again, it plays `catches`. It burns only while the player sees the world, as a level played alone stands still behind the loading screen.

More in [particles](../../docs/particle.md#making-an-effect) and [a sound with no entity](../../docs/audio/using.md#a-sound-with-no-entity).

## The wind

`Wind` (`src/wind.h`) rides an entity of the harbor. The square has none, so there `findInScene<Wind>()` gives null and nothing takes the flame. It goes by the time the player has seen the level, `playTime()`: from `first` on, a gust comes every `every` seconds, warned `warning` seconds before it blows for `length`. Its entity's `AudioSource` is the gust, whose rise is the warning, so the wind starts it as each warning begins:

<!-- snippet: src/wind.cpp -->
```cpp
if (warned() == m_risen) return;
m_risen = !m_risen;
// Each lamp lit brings the storm nearer, and it comes in with the gusts.
const Round* round = findInScene<Round>();
if (round && round->lamps() > 0) m_storm = std::max(m_storm, static_cast<float>(round->lit()) / static_cast<float>(round->lamps()));
// Somebody else has set it since the last gust, such as whoever edits the scene while it plays.
const WeatherSettings& weather = scene().environment().weather;
if (!(weather == m_asked)) {
    const float calm = m_calm.windSpeed;
    m_calm = weather;
    // Its wind may still be the gust's.
    if (weather.windSpeed == m_asked.windSpeed) m_calm.windSpeed = calm;
}
ask(m_risen ? std::max(speed, m_calm.windSpeed) : m_calm.windSpeed, m_risen ? warning : length);
AudioSource* gust = tryGet<AudioSource>();
if (gust && m_risen) gust->playing = true;
```

The gust itself is the weather's. `ask` takes the calm weather, as the scene was saved with it or as somebody has set it since, mixes the engine's Storm into it by the share of the lamps lit, `m_storm`, and asks for that at the gust's speed, or at its own where that is higher. The rain waits until half of them are lit, so one sees the storm come nearer first. The weather glides there while the warning is heard, and back once the gust is over, so the trees, the smoke and the rain bow in it with no more code:

<!-- snippet: src/wind.cpp -->
```cpp
WeatherSettings worst = m_calm;
worst.set(WeatherPreset::Storm);
WeatherSettings& weather = scene().environment().weather;
weather               = WeatherSettings::mix(m_calm, worst, m_storm);
weather.rain          = glm::mix(m_calm.rain, worst.rain, std::max(2.0f * m_storm - 1.0f, 0.0f));  // From half of the lamps on.
weather.windSpeed     = windSpeed;
weather.changeSeconds = seconds;
```

A gust drains the flame unless something stands between it and the wind. The flame asks with a ray from its fire into the wind, `shelter` meters long. `cast` looks past the player it rides, so only a wall, a shed or a crate counts:

<!-- snippet: src/flame.cpp -->
```cpp
const Wind* wind = findInScene<Wind>();
const glm::vec3 into = wind ? -wind->toward() : glm::vec3(0.0f);
bool gust = wind && wind->blowing() && !wasOut;
if (gust && Math::hasDirection(into)) gust = !cast(worldPosition(fire), into, wind->shelter);
```

The flames lean in the weather's wind by a share of it, `leans`. Out in a gust the flame gives its emitter's `wind` the whole of it, and they are blown over.

More in [the weather](../../docs/weather.md#changing-it), [queries](../../docs/physics/using.md#queries) and [a source](../../docs/audio/using.md#a-source).

## The level

`Round` (`src/round.h`) is a level's rules. In the square it rides the gate, whose trigger box spans the way out. Its one field, `title`, names the level. The menus list the levels by that name, each with its scene and the most seconds each medal allows, so LEVELS can show the times of a level that is not loaded:

<!-- snippet: prefabs/screens.json -->
```json
{
  "bronze": 68.0,
  "gold": 22.0,
  "scene": "scenes/square.json",
  "silver": 34.0,
  "title": "THE SQUARE"
},
```

It counts the level's lamps and lanterns with `forEachBehavior<Lamp>` rather than being told how many there are, so a lamp added in the editor counts with no change to the code. On each `LampLit` it counts the lamp and keeps the time it was lit at, for the splits. The last lamp ends the level, with the medal its time earns:

<!-- snippet: src/round.cpp -->
```cpp
m_done = true;
const float time = m_seconds - m_start;
Medal medal = time <= m_level.bronze ? Medal::Bronze : Medal::None;
if (time <= m_level.silver) medal = Medal::Silver;
if (time <= m_level.gold) medal = Medal::Gold;
m_levels.push_back(Result{title, time, medal, m_lanternsLit, m_lanterns, m_splits});
```

Then the round keeps the bests, as a section below tells, and opens the gate. Each leaf is an entity under the gate whose `Animation` holds its swing as keyframes, and the hinge's creak and the town's bell are `AudioSource`s under it that do not play on start, so opening is starting them:

<!-- snippet: src/round.cpp -->
```cpp
forEachPartWith<Animation>([](EntityId, Animation& gate) { gate.playing = true; });
forEachPartWith<AudioSource>([](EntityId, AudioSource& hinge) { hinge.playing = true; });
events().emit(LevelLit{time, medal});
```

`LevelLit` tells the HUD, the menus and the ghost that the level is lit. The clock is the time carried from the levels before and `playTime()`, the world's seconds since the player first saw it. It stands while the game is paused, so a menu stops it:

<!-- snippet: src/round.cpp -->
```cpp
if (!m_done) m_seconds = m_start + static_cast<float>(playTime());
```

More in [walking the hierarchy](../../docs/ecs/hierarchy.md#walking-it), [keyframe tracks](../../docs/animation/using.md#keyframe-tracks) and [time and pause](../../docs/script/using.md#time-and-pause).

## The next level

Walking through the open gate enters its trigger. Every behavior of the old world goes when the next one loads, so the run crosses as state the session carries (`carried<T>()`): the round leaves it there, the next level's round takes it on start, and the scene loads:

<!-- snippet: src/round.cpp -->
```cpp
void Round::onTriggerEnter(EntityId other) {
    if (!m_done || ended() || !has<CharacterController>(other)) return;
    carried<NextRun>() = Run{false, m_seconds, m_levels};
    loadScene(m_next);
}
```

`loadScene` waits for the frame to end, and the new world loads under the loading screen. The menus start a run the same way: `play` carries a level alone or the town, `restart` the run as it came into the level, and `again` a new one. The gate leads to the level after this one in the town's order, and a new run of the town starts at its first: the order is `levels`, which `Menus` keeps in `prefabs/screens.json`. The harbor is the last, so its last lamp ends the run. A round whose title the list lacks says so in the log.

A level of your own needs its title, scene and medal times in `levels`, and a row in the main menu, on LEVELS and on the end screen: copy `Level 2` in each and call the copy `Level 3`. The log names a row that is not there. Every level but the last needs a way on, a trigger on its `Round`'s entity as the square's gate has. The harbor has none, so give it one when your level comes after it. When you take a level out of the list, delete its three rows too, because nothing hides them.

The loading screen is the game's own. `loading` in `project.json` shows the finished square while a run starts, and the finished harbor while the gate leads there:

<!-- snippet: project.json -->
```json
"loading": {
  "picture": "loading/square.jpg",
  "scenes": [
    {
      "picture": "loading/harbor.jpg",
      "scene": "scenes/harbor.json"
    }
  ]
},
```

More in [behavior](../../docs/script/using.md#behavior), [physics events](../../docs/physics/using.md#events) and [the loading screen](../../docs/ui/using.md#the-loading-screen).

## Keeping the bests

The bests are the player's, so they go in `progress.json` in the player's own folder, not the project. `playerFile` names it. The record is a plain struct with a reflect block:

<!-- snippet: src/round.h -->
```cpp
struct Progress {
    std::map<std::string, Result> levels;
    Result                        town;
};
```

`readOwnFile` and `writeOwnFile` read and write it whole. A field missing or damaged in the file reads as its default, never an error, so the round reads the file again as it keeps a level, and writes back only what beats the record:

<!-- snippet: src/round.cpp -->
```cpp
Progress progress = readOwnFile<Progress>(playerFile(PROGRESS));
keep(progress.levels[title], m_levels.back());
if (ended() && !m_alone) keep(progress.town, total());
writeOwnFile(playerFile(PROGRESS), progress);
```

A level's best keeps its time at each lamp. So at each lamp the round sends a `Split`: this level's time at it less the best's at as many lamps. The HUD shows it under the clock.

More in [a game's own files](../../docs/io/using.md#a-games-own-files).

## The ghost

`Ghost` (`src/ghost.h`) rides the root of `prefabs/ghost.json`: the lamplighter's body and `Animator`, with `assets/materials/ghost.material` on it, transparent and lit by itself, so it shows at night. As the player runs, the ghost keeps a `Pose` `rate` times a second: where they stand, which way they face and how fast they go. When the level is lit in less time than the ghost took, or for the first time, it writes the run in a file of the player's for that level alone, such as `ghosts/THE SQUARE.json`. The run keeps its own rate beside its poses, so a ghost keeps its pace when `rate` is tuned. Then it runs the best back, pose by pose:

<!-- snippet: src/ghost.cpp -->
```cpp
Transform& body = get<Transform>();
body.position   = glm::mix(from.at, to.at, part);
body.rotation   = glm::slerp(Math::fromYawPitch(from.yaw, 0.0f), Math::fromYawPitch(to.yaw, 0.0f), part);
playBySpeed(over ? 0.0f : glm::mix(from.speed, to.speed, part));

const glm::vec3 player = worldPosition(m_player);
const glm::vec3 eye    = worldPosition(camera());
const bool between     = glm::distance(eye, body.position) < glm::distance(eye, player);
setHidden(entity(), between || glm::distance(player, body.position) < clear);
```

`playBySpeed` with the speed it kept runs it on the player's own clips. It hides near the player and where it would stand between them and the camera, before a best is set, and while GHOST is off in SETTINGS: `choice("Ghosts")`, which the engine keeps for the player.

More in [choosing a clip by speed](../../docs/animation/using.md#choosing-a-clip-by-speed) and [a game's own files](../../docs/io/using.md#a-games-own-files).

## The HUD

The HUD is a canvas in `prefabs/screens.json`: the lamps and lanterns lit at the top left, the clock at the top right with the split under it after each lamp, or else the best to beat, the flame's meter and its seconds at the bottom left, the prompt, the wind's warning and the banner. `Hud` (`src/hud.h`) rides the canvas and writes them every frame from the round, which owns the numbers, so the two never disagree. It writes in `onRealtimeUpdate`, which runs behind a menu too, so the first frame after PLAY has them already:

<!-- snippet: src/hud.cpp -->
```cpp
setText(findPart("Lamps"), "LAMPS " + outOf(round->lit(), round->lamps()));
setText(findPart("Lanterns"), "LANTERNS " + outOf(round->lanternsLit(), round->lanterns()));
show("Lanterns", round->lanterns() > 0);
setText(findPart("Clock"), clockText(round->seconds()));
show("Split", m_splitLeft > 0.0f);
show("Banner", m_bannerLeft > 0.0f);
```

`findInScene<Round>()` finds the level's one round, and `findPart` a part of the canvas by its name. `setText` writes a part's words, and `show` hides or shows it. The medals' texts draw in capitals (`UIText::capitals`), so a medal is written by its name. The split and the banner answer events: `Split` shows the split, in `ahead`'s color or `warning`'s, and `LevelLit` the banner, with the level's time and medal. The prompt names the key the player bound to `Use`, and says NO FLAME once the flame is out. There are no panels: the words are shadowed, and those at the top lie over a faint shade (`Top Shade`), so they read over a lit wall.

A mark stands over each lamp still to light, where the lamp is on the screen. `screen()` is the view the frame draws, and `toCanvas` turns a point of the world into a place on the canvas, or none when it is behind the camera:

<!-- snippet: src/hud.cpp -->
```cpp
const UICanvas*  canvas = tryGet<UICanvas>();
const ScreenView view   = screen();
for (const Mark& one : m_marks) {
    const Lamp* lamp = findBehavior<Lamp>(one.lamp);
    std::optional<glm::vec2> at;
    if (canvas && lamp && !lamp->lit()) at = view.toCanvas(worldPosition(one.light), *canvas);
    setHidden(one.mark, !at);
    UIElement* element = tryGet<UIElement>(one.mark);
    if (element && at) element->position = *at;
}
```

The marks are copies of `prefabs/mark.json`, one a lamp, made on start by `instantiate` under the HUD's `Marks`. In play the mouse turns the camera, so the HUD hides the cursor on start; every menu frees it.

More in [the component model](../../docs/ui/using.md#the-component-model), [text](../../docs/ui/using.md#text) and [the world on the screen](../../docs/ui/using.md#the-world-on-the-screen).

## The menus

Every other screen is a canvas in `prefabs/screens.json` that pauses the game while it shows (`pausesGame`), so no code stops the world or frees the cursor: the main menu, LEVELS, SETTINGS, the pause menu and the end screen. The main menu is saved shown, so a level opens still, under it. The pause menu's `toggleAction` is `Menu`, so the engine opens it on Escape and closes it again, and a menu opened over another goes back to it on its own `backAction`:

<!-- snippet: prefabs/screens.json -->
```json
"UICanvas": {
  "backAction": "",
  "pausesGame": true,
  "referenceHeight": 1080.0,
  "referenceWidth": 1680.0,
  "sortOrder": 10,
  "toggleAction": "Menu"
}
```

`Menus` (`src/menus.h`) answers every button of them, each found in its menu, such as `home`, by `findPart` and heard through `onClick`. `openOver` shows a menu over the one on top by `openMenu`, and a Back button's `closeMenu` shows that one again:

<!-- snippet: src/menus.cpp -->
```cpp
onClick(findPart(home, "Play"), [this] { play(0, false); });
onClick(findPart(home, "Levels"), [this] { openOver(LEVELS); });
onClick(findPart(home, "Settings"), [this] { openOver(SETTINGS); });
```

PLAY plays the town from its first level in `levels`, and LEVELS a level alone, each by the round's `play`: from where it stands when the menu is over that level, else from its scene. MAIN MENU loads `project().entryScene`, the scene `project.json` opens on, rather than naming it a second time. The card in the main menu's corner holds the player's bests, each level's and the whole run's, written by the same `showResult` as the rows of LEVELS; the pause menu's holds the level so far: its time, lamps and lanterns, its best and the time for each medal. The main menu and the pause menu show without the game's call, the one from the start and on Back, the other on the Menu action, so they are written while they show, and so is LEVELS, which gives the medal times of the level under the pointer, and for THE TOWN how its medal is won; the end screen is written where `openOver` opens it:

<!-- snippet: src/menus.cpp -->
```cpp
for (const std::string_view menu : {MAIN, LEVELS, PAUSE}) {
    if (shown(menu)) fill(menu);
}
```

SETTINGS is all data: tabs over a page each, GAME, CONTROLS, VIDEO, GRAPHICS and SOUND. Each tab is a `UITab`, so a click shows its page and hides the others, and the chosen tab rests in the lamplight; the file saves every page but GAME's hidden. Each row is a `UISetting`, which shows one of the player's settings and changes it, and the engine keeps it for the player's next start: the field of view; the mouse's speed and the inverted look; the window, the render scale, vsync, the frame cap and SHOW STATS, the frame rate, its lows and the frame's times that a `UIStats` shows on one line in the HUD's corner; the quality and each graphics option it sets, the quality reading CUSTOM while they match no tier; and the volumes, the whole game's and under it the music's and the effects'. MUSIC and EFFECTS each name a bus that `project.json` lists in `soundBuses`, and a sound that names none plays on its `defaultSoundBus`, Effects. A choice of a quantity reads it from its option's words, so `67%` is a render scale of 0.67 and NONE no frame cap, and each slider's `readout` is the text at its right that shows its value. Each row's `UIHint` is what the description beside the page says while the pointer is over the row; over no row, it says what the page is for. CONTROLS also has a `UIKeyBinding` for each action but `Menu`, one for each way of an axis, which rebinds it. GHOST is the game's own choice, which `project.json` lists under `choices`: its `UISetting` names it with `Game`.

Every button clicks. The UI sends a `UIClickEvent` for any button pressed, so one listener plays `click`, with no place in the world, so it neither pans nor echoes:

<!-- snippet: src/menus.cpp -->
```cpp
subscribe([this](const UIClickEvent&) { playFlatSound(click); });
```

The main menu and the end screen each hold a `Music` source that loops, has no place and plays under the music's volume (`bus`). Each plays on start, and the engine silences a source while it is hidden, so each is heard only while its menu shows. The end screen opens `endAfter` seconds after the run's last level is lit: the run's time, NEW BEST and by how much, and each level's time, medal and lanterns, seen through the level's `EndView`, a camera off until then that `show` turns on in place of the player's.

More in [menus that pause the game](../../docs/ui/using.md#menus-that-pause-the-game), [interaction](../../docs/ui/using.md#interaction), [settings](../../docs/ui/using.md#settings), [tabs](../../docs/ui/using.md#tabs), [key buttons](../../docs/ui/using.md#key-buttons) and [a sound with no entity](../../docs/audio/using.md#a-sound-with-no-entity).

## The frame time

`bench.json` lists where `vkm bench` times the game: each level's start, the square from above, as it begins and again with every lamp and lantern lit (`lit`, which each `Lamp` hears as `BenchViewEvent`), the street, the gate, the cove, the pier, the lighthouse and the harbor, the pole's flame up close at the start, the harbor through a gust with the ghost running, the harbor in the whole storm (`storm`, which the `Wind` hears the same way), and a walk along its pier in a blizzard, over deep snow (`snow`, as well). The highest and the lowest quality each have a budget there, for the average frame and for the slowest 1%. Time it with a best kept, so that the ghost runs too.

More in [measuring a change](../../docs/tools/testing.md#measuring-a-change).

## Credits

The models and textures are from [Poly Haven](https://polyhaven.com), all under CC0. The lighthouse, the rowboats, the boathouse, the fountain's basin, the pole, the braziers' logs and the lamplighter's clothes and cap are the example's own.

- [Modular Urban Apartments Facade](https://polyhaven.com/a/modular_urban_apartments_facade) by James Ray Cock: the houses' fronts
- [Street Lamp 01](https://polyhaven.com/a/street_lamp_01) by Josh Dean: the lamps
- [Gothic Statue](https://polyhaven.com/a/gothic_statue) by Benny Weimer: the fountain's statue
- [Lion Head](https://polyhaven.com/a/lion_head) by Tina: the fountain's spouts
- [Water Manhole Cover](https://polyhaven.com/a/water_manhole_cover) by Raunox: the drain
- [Painted Wooden Bench](https://polyhaven.com/a/painted_wooden_bench) by Kirill Sannikov: the benches
- [Outdoor Table Chair Set 01](https://polyhaven.com/a/outdoor_table_chair_set_01) by James Ray Cock: the cafe's tables
- [Tea Set 01](https://polyhaven.com/a/tea_set_01) by James Ray Cock, Rico Cilliers and Jurita Burger: the cafe's tea
- [Standing Chalkboard 01](https://polyhaven.com/a/standing_chalkboard_01) by ParzivalCG: the cafe's board
- [Wooden Lantern 01](https://polyhaven.com/a/wooden_lantern_01) by James Ray Cock: the lanterns
- [Stone Fire Pit](https://polyhaven.com/a/stone_fire_pit) by Sebastian Platen: the braziers' stones
- [Wicker Basket 01](https://polyhaven.com/a/wicker_basket_01) by Kuutti Siitonen: the stall's baskets
- [Food Apple 01](https://polyhaven.com/a/food_apple_01) by Oliver Harries: the apples
- [Postcard Set 01](https://polyhaven.com/a/postcard_set_01) by James Ray Cock and Jurita Burger: the notices
- [Planter Box 01](https://polyhaven.com/a/planter_box_01) by James Ray Cock: the flower boxes
- [Celandine 01](https://polyhaven.com/a/celandine_01) by Rob Tuytel and Rico Cilliers: the flowers
- [Island Tree 02](https://polyhaven.com/a/island_tree_02) by Rob Tuytel and Rico Cilliers: the trees on the hills
- [Tree Small 02](https://polyhaven.com/a/tree_small_02) by Rico Cilliers: the square's trees, their leaves cut to one quad each
- [Shrub 02](https://polyhaven.com/a/shrub_02) by Rico Cilliers: the shrubs
- [Grass Bermuda 01](https://polyhaven.com/a/grass_bermuda_01) by Rico Cilliers: the grass cards' image
- [Wine Barrel 01](https://polyhaven.com/a/wine_barrel_01) by James Ray Cock: the barrels
- [Wooden Crate 01](https://polyhaven.com/a/wooden_crate_01) by James Ray Cock: the crates
- [Wooden Bucket 01](https://polyhaven.com/a/wooden_bucket_01) by James Ray Cock: the buckets
- [Wooden Ladder](https://polyhaven.com/a/wooden_ladder) by Miroslav Turura: the boathouse's ladder
- [Lifebuoy](https://polyhaven.com/a/lifebuoy) by Hank Kaamura: the boathouse's lifebuoy
- [Rock Moss Set 01](https://polyhaven.com/a/rock_moss_set_01) by Kless Gyzen: the rocks at the waterline
- [Dutch Ship Medium](https://polyhaven.com/a/dutch_ship_medium) by James Ray Cock, Rico Cilliers and Nicolò Zubbini: the ship
- [Ocean Buoy](https://polyhaven.com/a/ocean_buoy) by Mateusz Sadek: the buoys
- [Square Cobblestone](https://polyhaven.com/a/square_cobblestone) by Sơn Nguyễn: the gutters
- [Brick Pavement 02](https://polyhaven.com/a/brick_pavement_02) by Charlotte Baglioni: the paving and the copings
- [Large Grey Tiles](https://polyhaven.com/a/large_grey_tiles) by Rob Tuytel: the sidewalks
- [Granite Tile](https://polyhaven.com/a/granite_tile) by Charlotte Baglioni: the curbs and the fountain
- [Rustic Stone Wall](https://polyhaven.com/a/rustic_stone_wall) by Dimitrios Savva: the chimneys, the planters and the gate's piers
- [Clay Roof Tiles 02](https://polyhaven.com/a/clay_roof_tiles_02) by Amal Kumar: the roofs
- [Dirt](https://polyhaven.com/a/dirt) by Charlotte Baglioni: the wear before the doors
- [Rough Linen](https://polyhaven.com/a/rough_linen) by colormass and Rico Cilliers: the awnings, the stall's cover and the rope
- [Blue Painted Planks](https://polyhaven.com/a/blue_painted_planks) by Rob Tuytel: shutters, signs and the boats' hulls
- [Green Rough Planks](https://polyhaven.com/a/green_rough_planks) by Rob Tuytel: shutters, signs and the boathouse's door
- [Weathered Planks](https://polyhaven.com/a/weathered_planks) by Dario Barresi and Dimitrios Savva: the window boxes, the stall, the cart, the notice board, the boathouse and the boats' insides
- [Worn Corrugated Iron](https://polyhaven.com/a/worn_corrugated_iron) by Jenelle van Heerden and Dimitrios Savva: the boathouse's roof
- [Old Planks 02](https://polyhaven.com/a/old_planks_02) by Rob Tuytel: the pier
- [Rough Wood](https://polyhaven.com/a/rough_wood) by Rob Tuytel: the posts, the piles, the gate, the pole and the braziers' logs
- [Aerial Grass Rock](https://polyhaven.com/a/aerial_grass_rock) by Rob Tuytel: the hillsides
- [Rocky Terrain 02](https://polyhaven.com/a/rocky_terrain_02) by Amal Kumar: the fields
- [Coast Sand 01](https://polyhaven.com/a/coast_sand_01) by Rob Tuytel: the beach
- [Damp Beach Sand](https://polyhaven.com/a/damp_beach_sand) by Dimitrios Savva: the wet sand
- [Caban](https://polyhaven.com/a/caban) by colormass and Rico Cilliers: the lamplighter's coat
- [Ribbed Corduroy](https://polyhaven.com/a/ribbed_corduroy) by colormass and Rico Cilliers: his trousers
- [Brown Leather](https://polyhaven.com/a/brown_leather) by Rob Tuytel: his boots, gloves, belt and buttons
- [Knitted Fleece](https://polyhaven.com/a/knitted_fleece) by colormass and Rico Cilliers: his scarf
- [Poly Wool Herringbone](https://polyhaven.com/a/poly_wool_herringbone) by colormass and Rico Cilliers: his cap

The sounds are recordings from [Freesound](https://freesound.org), all under CC0, cut, mixed and leveled for the game:

- [Plomodiern evening birds](https://freesound.org/s/690330/) by bruno.auzet: the swifts at dusk
- [Crickets in French countryside, summer evening](https://freesound.org/s/345655/) by etienne.leplumey: the crickets at dusk
- [130720_Trogir_17Gradska_4824](https://freesound.org/s/195725/) by blaukreuz: the town behind the dusk
- [Water from a Fountain Splashing into the Basin](https://freesound.org/s/863058/) by bassimat: the fountain
- [wind_gusts_soft](https://freesound.org/s/352721/) by joseph.larralde: the harbor's gusts
- [Calm ocean waves](https://freesound.org/s/578524/) by SamsterBirdies: the surf
- [Water lapping on lake Pukaki, South Island, New Zealand](https://freesound.org/s/528067/) by laughatlantic: the water at the pier
- [Herring Gull 2](https://freesound.org/s/538015/) by Canardo55: the gulls
- [Creaking pier](https://freesound.org/s/191497/) by morosopher: the boats creaking
- [Mooring Rope](https://freesound.org/s/145721/) by Rmutt: the mooring ropes
- [Fire crackling in fireplace](https://freesound.org/s/382616/) by Davor: the braziers
- [Hiking Boot Footsteps on Stone](https://freesound.org/s/521590/) by Fission9: the steps on stone
- [Footsteps on Wooden Pier](https://freesound.org/s/881591/) by sdavega: the steps on wood
- [Footsteps wearing sneakers and jeans walking on dry sand in the desert](https://freesound.org/s/705743/) by felix.blume: the steps and landings on sand
- [Human jumping down to gravel w/ impact](https://freesound.org/s/819656/) by DeqstersLab: the landing on stone
- [MatchStrike01](https://freesound.org/s/181567/) by kingsrow: a lamp's lighting
- [Torch - Ignite flame on soft](https://freesound.org/s/386385/) by ldezem: a lantern's lighting, and the flame catching again
- [Candle flicker/ blown out x4](https://freesound.org/s/204531/) by peridactyloptrix: the flame in a gust
- [04_Extinguishing of candle.wav](https://freesound.org/s/499020/) by 16FThumaF: the flame going out
- [Church Bell.wav](https://freesound.org/s/611469/) by Kalomina: the bell as a level is lit
- [gate big rusty metal door garage open heavy creak rattle](https://freesound.org/s/637583/) by kyles: the gate
- [Mouse 2 Button Long Click](https://freesound.org/s/687108/) by aphom000: the buttons
- [Impact Sounds](https://kenney.nl/assets/impact-sounds) by Kenney, under CC0: the landing on wood

The music is [Remember the time we use to play](https://opengameart.org/content/remember-the-time-we-use-to-play) by Komiku, under CC0, on the main menu and the end screen.

The lamplighter's body and its clips are the mannequin and clips of the [Universal Animation Library](https://quaternius.com/packs/universalanimationlibrary.html) by Quaternius, under CC0.
