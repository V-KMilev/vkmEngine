# Light the Town

One player, third person, two levels. At dusk you light the six lamps of a town square, and its gate opens onto the harbor, where four more wait in the dark, the lighthouse among them. The clock runs from the square to the harbor's last lamp, and your best time is kept.

```sh
vkm new town -t light_the_town   # your own copy of the example
cd town
vkm run                          # build, cook and play
vkm edit                         # or open it in the editor
```

In the engine's source tree, `./tools/vkm run examples/light_the_town` plays it where it is.

W A S D or the arrows walk, Left Shift runs, Space jumps, E lights the lamp in reach, the right mouse button held turns the camera, and Escape pauses.

This page walks through all of `src/`, in the order you would write it. [Scripting](../../docs/script/using.md) is the reference for behaviors.

## The project

`project.json` names the game, its icon, the scene it opens on and its actions. `CMakeLists.txt` compiles every `.cpp` under `src/` into the gameplay module, which every host loads. `src/module.cpp` is the module's entry and nothing more, as each behavior registers itself through its `VKM_BEHAVIOR` block:

<!-- snippet: src/module.cpp -->
```cpp
#include "system/script/behavior_api.h"

VKM_GAME_MODULE()
```

`system/script/behavior_api.h` is the one engine header a game includes. More in [the gameplay module](../../docs/script/using.md#the-gameplay-module) and [a project](../../docs/io/using.md#a-project).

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

`scenes/square.json` is the first level and `scenes/harbor.json` the second, both made in the editor. Much of what is in them needs no code. The ground is a terrain and the sea a `Water`; the crates, the ship and the buoys float by a `Buoyancy`; and the camera follows the player by a `FollowCamera`, whose `target` is the player's entity and which turns while `Look` is held:

<!-- snippet: scenes/square.json -->
```json
"FollowCamera": {
  "distance": 4.5,
  "height": 1.5,
  "lookAction": "Look",
  "maxPitch": 1.0471976,
  "minPitch": -1.2217305,
  "sensitivity": 0.0035,
  "target": 116
},
```

What both levels use is a prefab in `prefabs/`: the lamp, the crate, the player, the houses, and the screens (the HUD and the pause menu). A change to a prefab reaches every copy of it. Each level adds its own: the square its gate and main menu, the harbor its lighthouse and end screen.

More in [prefabs](../../docs/io/using.md#prefabs), [cameras](../../docs/render/using.md#cameras), [floating things](../../docs/water.md#floating-things) and [the editor](../../docs/editor/using.md).

## The lamp

`Lamp` (`src/lamp.h`) rides the root of `prefabs/lamp.json`, which holds both of a lamp's looks: a cold `Bulb`, and a `Lit` part authored `Hidden`, holding the glowing bulb, the light, a burst of sparks and a chime set to play on start. Lighting the lamp swaps the two. Showing `Lit` fires its burst and plays its chime, so the effects are made in the prefab, not in code:

<!-- snippet: src/lamp.cpp -->
```cpp
void Lamp::light() {
    if (m_lit) return;
    m_lit = true;
    if (Light* bulb = scene().tryGet<Light>(findPartWith<Light>())) {
        m_full          = bulb->intensity;
        bulb->intensity = 0.0f;
    }
    setHidden(scene(), findPart("Bulb"), true);
    setHidden(scene(), findPart("Lit"), false);
    events().emit(LampLit{entity()});
}
```

The light starts dark, and `onUpdate` brings it up to the intensity it was authored with over `fade` seconds. `fade` is a field: the reflect block under the class lists it, so the editor shows it and the scene saves it. The harbor's lighthouse is a `Lamp` of its own that takes 2.5 seconds where a street lamp takes 1.5:

<!-- snippet: src/lamp.h -->
```cpp
VKM_BEHAVIOR(::Town::Lamp)
    VKM_F(fade, 0.0f, 10.0f, "Seconds the light takes to come up")
VKM_REFLECT_END()
```

`LampLit` (`src/town.h`) is a plain struct, as any struct is an event. `emit` runs its listeners at once, so the round and the HUD hear of the lamp in the same tick.

More in [hiding](../../docs/ecs/hierarchy.md#hiding), [fields](../../docs/script/using.md#fields) and [events](../../docs/core/events.md#using-it).

## The lamplighter

`Walker` (`src/walker.h`) rides the root of `prefabs/player.json`, a `CharacterController` with its capsule and body. It does not move the body: it writes what the player wants, and the controller's system walks it there, sliding along walls and climbing steps. It writes it in `onFixedUpdate`, where `pressed` and `axis` read the tick's input, and `alongView` turns the keys to where the camera looks:

<!-- snippet: src/walker.cpp -->
```cpp
const float     speed = held("Run") ? runSpeed : walkSpeed;
const glm::vec3 move  = alongView(axis("Move/Right"), axis("Move/Forward")) * speed;
controller->moveInput = move;
if (pressed("Jump")) controller->jumpRequested = true;
if (pressed("Use")) {
    if (Lamp* lamp = lampInReach()) lamp->light();
}
```

`lampInReach` is the nearest unlit lamp within `reach` across the ground, found by `forEachBehavior<Lamp>`; the HUD asks it too, for its prompt.

The body turns toward where it goes and plays its clips by the speed the controller measured it moving at, `measuredSpeed`. The `Animator` on its rig lists idle, walk and run by speed (`speedClips`), so one call picks the clip and fades to it. Off the ground it holds the jump's last pose:

<!-- snippet: src/walker.cpp -->
```cpp
if (controller->grounded) {
    playBySpeed(controller->measuredSpeed);
} else {
    playAnimation(jumpClip, DEFAULT_FADE, AnimationEnd::Hold);
}
```

The footsteps are markers on the walk and run clips. A model file carries none, so they are written in `assets/walking.fbx.import` and `assets/running.fbx.import`. Each marker the clip passes sends an `AnimationEvent`, and the walker plays a step for it, its pitch and loudness varied a little so a stride does not repeat:

<!-- snippet: src/walker.cpp -->
```cpp
subscribe([this, rig](const AnimationEvent& event) {
    if (event.entity == rig && event.marker == "footstep") playSound(footstep, STEP_VOLUME, STEP_SPREAD);
});
```

Wading into the sea, the walker asks `waterAt` how deep its feet are. Past a body's height it puts the player back where it started, and stills the body:

<!-- snippet: src/walker.cpp -->
```cpp
const glm::vec3   feet = worldPosition();
const WaterSample sea  = waterAt(feet);
if (sea.wet && sea.surface - feet.y > DEEP) {
    get<Transform>().position = m_startPosition;
    get<Transform>().rotation = m_startRotation;
    if (Rigidbody* body = tryGet<Rigidbody>()) body->linearVelocity = glm::vec3(0.0f);
```

Writing a dynamic body's `Transform` is all it takes to put it there. `Rigidbody::markTeleport` is for a kinematic body, whose speed is measured from how it moves.

More in [the character controller](../../docs/physics/using.md#the-character-controller), [input on the tick](../../docs/input.md#on-the-tick), [skeletal clips](../../docs/animation/using.md#skeletal-clips), [markers](../../docs/animation/using.md#markers), [a sound with no entity](../../docs/audio/using.md#a-sound-with-no-entity) and [where the water is](../../docs/water.md#where-the-water-is).

## The level

`Round` (`src/round.h`) is a level's rules. In the square it rides the gate, whose trigger box spans the way out, and says which scene the gate leads to and the banner the HUD shows:

<!-- snippet: scenes/square.json -->
```json
"properties": {
  "banner": "THE SQUARE IS LIT",
  "next": "scenes/harbor.json"
},
"type": "Round"
```

It counts the level's lamps with `forEachBehavior<Lamp>` rather than being told how many there are, so a lamp added in the editor counts with no change to the code. On the last `LampLit` it opens the gate. Each leaf is an entity under the gate whose `Animation` holds its swing as keyframes, so opening is starting them:

<!-- snippet: src/round.cpp -->
```cpp
subscribe([this](const LampLit&) {
    if (m_done || lit() < lamps()) return;
    m_done = true;
    for (const EntityId part : HierarchyOperations::collectSubtree(scene(), entity())) {
        if (Animation* gate = scene().tryGet<Animation>(part)) gate->playing = true;
    }
```

More in [walking the hierarchy](../../docs/ecs/hierarchy.md#walking-it) and [keyframe tracks](../../docs/animation/using.md#keyframe-tracks).

## The next level

Walking through the open gate enters its trigger, and the round saves the run's time and loads the next scene:

<!-- snippet: src/round.cpp -->
```cpp
void Round::onTriggerEnter(EntityId other) {
    if (!m_done || next.empty() || !scene().has<CharacterController>(other)) return;
    writeOwnFile(playerFile(PROGRESS), {{"best", m_best}, {"run", m_seconds}});
    loadScene(next);
}
```

`loadScene` waits for the frame to end, and the new world loads under the loading screen. Every behavior of the old world goes with it, so the clock crosses in a file. The harbor's `Round` has no `next`: its last lamp ends the run, and the end screen shows.

More in [behavior](../../docs/script/using.md#behavior), [physics events](../../docs/physics/using.md#events) and [the loading screen](../../docs/ui/using.md#the-loading-screen).

## Saving the time

The run's time and the best are the player's, so they go in `progress.json` in the player's own folder, not the project. `playerFile` names it, and `readOwnFile` and `writeOwnFile` read and write it as JSON, each write whole or not at all. Each level reads the run it was handed, then clears it on disk, so a run quit halfway starts again from nothing:

<!-- snippet: src/round.cpp -->
```cpp
nlohmann::json progress = readOwnFile(playerFile(PROGRESS));
m_seconds = progress.value("run", 0.0f);
m_best    = progress.value("best", 0.0f);
// A run that is left or quit starts again from nothing.
progress["run"] = 0.0f;
writeOwnFile(playerFile(PROGRESS), progress);
```

The harbor's last lamp keeps the better time:

<!-- snippet: src/round.cpp -->
```cpp
m_best = m_best > 0.0f ? std::min(m_best, m_seconds) : m_seconds;
writeOwnFile(playerFile(PROGRESS), {{"best", m_best}, {"run", 0.0f}});
```

The clock is `onUpdate`, which does not run while the game is paused, so a menu stops it. The world does run under the loading screen, so the clock skips while `isCovered()` and counts only what the player sees:

<!-- snippet: src/round.cpp -->
```cpp
if (!ended() && !isCovered()) m_seconds += dt;
```

More in [a game's own files](../../docs/io/using.md#a-games-own-files) and [time and pause](../../docs/script/using.md#time-and-pause).

## The HUD

The HUD is a canvas in `prefabs/screens.json` with four `UIText`s: the lamp count, the clock, the prompt and the banner, the last two authored `Hidden`. `Hud` (`src/hud.h`) rides the canvas and writes the text every frame from the round, which owns the numbers, so the two never disagree:

<!-- snippet: src/hud.cpp -->
```cpp
const std::string lamps = std::to_string(round->lit()) + " / " + std::to_string(round->lamps());
if (UIText* count = line("Lamps")) count->text = "LAMPS " + lamps;
if (UIText* clock = line("Clock")) clock->text = clockText(round->seconds());
Walker* walker = findInScene<Walker>();
show("Prompt", walker && walker->lampInReach());
```

`findInScene<Round>()` finds the level's one round, and `line` and `show` find a part of the canvas by its name. The banner answers an event: on the level's last `LampLit` the HUD shows it, and `after` hides it `bannerSeconds` later:

<!-- snippet: src/hud.cpp -->
```cpp
show("Banner", true);
after(bannerSeconds, [this] { show("Banner", false); });
```

More in [the component model](../../docs/ui/using.md#the-component-model), [text](../../docs/ui/using.md#text) and [another behavior](../../docs/script/using.md#your-first-behavior).

## The menus

There are three menus, each a canvas that pauses the game while it shows (`pausesGame`), so no code stops the world or frees the cursor:

- the main menu, in `scenes/square.json`, shown as the game opens, so the square waits under it;
- the pause menu, in `prefabs/screens.json`, authored hidden, which the engine shows and hides as `Menu` (Escape) is pressed, by its `toggleAction`;
- the end screen, in `scenes/harbor.json`, hidden until the run ends.

<!-- snippet: prefabs/screens.json -->
```json
"UICanvas": {
  "pausesGame": true,
  "referenceHeight": 1080.0,
  "sortOrder": 10,
  "toggleAction": "Menu"
}
```

The buttons are the game's to answer. `Menus` (`src/menus.h`) rides the pause menu and answers all three menus, each control heard by its entity through `onClick` or `onChange`. The volume slider sets the player's volume, `sound()`, and the quality choice a graphics tier, `graphics()`; the engine keeps both for the player's next start:

<!-- snippet: src/menus.cpp -->
```cpp
onClick(part(MAIN, "Play"), [this] { show(MAIN, false); });
onClick(part(PAUSE, "Resume"), [this] { show(PAUSE, false); });
onClick(part(END, "Play Again"), [this] { loadScene(project().entryScene); });
for (const std::string_view menu : {MAIN, PAUSE, END}) onClick(part(menu, "Quit"), [this] { quit(); });

if (UISlider* slider = scene().tryGet<UISlider>(part(PAUSE, "Volume"))) slider->value = sound().volume();
onChange(part(PAUSE, "Volume"), [this](float position) { sound().setVolume(position); });
```

A menu the level does not hold has no parts to find, so its buttons are never heard. Play Again loads `project().entryScene`, the scene `project.json` opens on, rather than naming it a second time. Once the run ends, `Menus::onUpdate` writes the time and the best on the end screen and shows it.

The quality choice's options are written from the menu's own list of tiers when it starts, so an option picks its tier by that list, not by the enum's order, and the prefab holds no words to disagree with it:

<!-- snippet: src/menus.cpp -->
```cpp
if (UIChoice* choice = scene().tryGet<UIChoice>(quality)) {
    choice->options.clear();
    for (const GraphicsPreset tier : TIERS) {
        if (graphics().quality() == tier) choice->index = static_cast<int>(choice->options.size());
        choice->options.push_back(tierName(tier));
    }
}
onChange(quality, [this](float option) { graphics().setQuality(TIERS[std::lround(option)]); });
```

More in [menus that pause the game](../../docs/ui/using.md#menus-that-pause-the-game), [interaction](../../docs/ui/using.md#interaction), [sliders, toggles and choices](../../docs/ui/using.md#sliders-toggles-and-choices), [the player's volume](../../docs/audio/using.md#the-players-volume) and [render settings](../../docs/render/using.md#render-settings).
