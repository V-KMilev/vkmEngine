# Behaviors in a game

A behavior is a C++ class of your game that gives an entity its rules. This page shows how to write one, which values a designer can tune, and what it can ask the engine for. It also says where to keep a value, what happens while the game is paused, and how your code is reloaded. Read it when you write your first one, and come back for the rules.

A behavior derives from `Behavior<T>`, overrides the hooks it needs, and sits on an entity in a `ScriptComponent`. In each tick behaviors run before animation and physics, so what `onFixedUpdate` writes moves the world in that same tick. A character's input is the exception. The controller reads it after the physics step, so the character moves from the next tick ([physics](../physics/using.md#the-character-controller)). A frame runs its ticks first, and `onUpdate` after them.

## Your first behavior

Your code is every `.cpp` file in the project's `src/`, and `vkm build` makes the project's module from it. Include `system/script/behavior_api.h`. It brings what every behavior uses: the base class, with input, physics queries and the network session, the module's entry, glm and the log, where a game's lines have the category `GAME`. Include each component a file names, and any other part of the engine it uses, such as the resource manager or a scene setting, by its path under `src/engine/`, so a change to one rebuilds only the files that use it.

**The class and its fields.** Derive from `Behavior<YourClass>`, put the values a designer tunes in a public block, and list them in a reflect block below the class, one `VKM_F` row for each field. The class name is the behavior's name: what a scene file stores, and what the editor lists.

```cpp
// src/crate.h
#pragma once

#include "system/script/behavior_api.h"

namespace Game {

namespace Engine = Vkm::Engine;

class Crate : public Engine::Behavior<Crate> {
    public:
        void onStart() override;
        void onFixedUpdate(float dt) override;
        void onCollisionEnter(const Engine::Collision& hit) override;

    public:
        float     pushStrength = 6.0f;
        glm::vec4 glowColor    = {1.0f, 0.6f, 0.2f, 1.0f};

        Engine::AssetRef<Engine::AudioClipAsset> thud;
};

} // namespace Game

VKM_BEHAVIOR(::Game::Crate)
    VKM_F(pushStrength, 0.0f, 20.0f, "How hard a push shoves it, m/s")
    VKM_F(glowColor)
    VKM_F(thud, "Played when it lands")
VKM_REFLECT_END()
```

A row takes the field alone, the field and a tip, or the field, a range and a tip. The inspector keeps the value in the range and shows the tip over the row, so the tip is the field's description and the class needs no comment for it. A number with the range 0 to 1 is a slider. A field whose name ends in `color` gets a color picker: a `glm::vec3` holds light, as a lamp's color does, and a `glm::vec4` a color of the UI ([colors](../ui/using.md#the-component-model)). `VKM_F_COLOR(name, "tip")` gives one to a color of any other name, and to a list of colors. A field without a row is runtime state: it is not saved, shown or copied. A behavior with nothing to tune still needs the block, without rows.

**Registering it.** The block registers the behavior, so `src/module.cpp` names none of them. A behavior whose header no `.cpp` includes is not compiled, and so not registered.

```cpp
#include "system/script/behavior_api.h"

VKM_GAME_MODULE()
```

**Attaching it.** In the editor, pick it from the entity's Add Component, under **Behaviors**. In code, `addBehavior` gives the entity a `ScriptComponent` if it has none, and returns the new behavior:

```cpp
addBehavior<Game::Crate>(entity).pushStrength = 9.0f;            // inside a behavior
Game::Crate& crate = addBehavior<Game::Crate>(scene, entity);  // elsewhere, such as where a player is made
```

**Reading input.** List the action once, in `project.json`'s `actions` - `"Push": ["E"]` - and ask for it by name ([input](../input.md)):

```cpp
// src/crate.cpp
#include "crate.h"

#include "base/math/axes.h"
#include "ecs/component/physics/rigidbody.h"

using namespace Vkm::Engine;

void Game::Crate::onStart() {
    LOG_INFO("Crate %u ready", entity().slot());
}

void Game::Crate::onFixedUpdate(float) {
    Rigidbody* body = tryGet<Rigidbody>();
    if (body && isSimulated() && pressed("Push")) body->linearVelocity += Math::WORLD_FORWARD * pushStrength;
}
```

**Collisions.** A body is a `Collider` and a `Rigidbody` together; a Collider alone touches nothing. `onCollisionEnter` / `onCollisionStay` / `onCollisionExit` and `onTriggerEnter` / `onTriggerStay` / `onTriggerExit` hear this entity's contacts ([physics](../physics/using.md#events)).

**A sound.** `playSoundAt` plays a sound once at a place, `playSound` plays it at this entity, and `playFlatSound` with no place, as for a menu's click. A sound that must follow something, loop or stop is an `AudioSource` ([audio](../audio/using.md)).

```cpp
void Game::Crate::onCollisionEnter(const Collision& hit) {
    playSoundAt(thud, hit.point);
}
```

**Another behavior.** `findBehavior<T>(entity)` gives the `T` on an entity, or null. `findInScene<T>()` gives the one `T` of the whole scene, for a behavior that a game has one of, such as a director or a menu.

**An event.** `subscribe` listens for the event that the lambda takes, until the behavior goes. The event can be a struct of your own ([events](../core/events.md)). A UI control is heard by its entity: `onClick(button, fn)`, `onChange(control, fn)` and `onSubmit(field, fn)` ([ui](../ui/using.md#interaction)).

```cpp
subscribe([this](const CrateReset& event) { reset(); });
```

Before writing a second behavior, read [Time and pause](#time-and-pause).

## Behavior

`BehaviorBase` (`system/script/behavior_base.h`) holds every hook and every call, and the comment at each says what it does. For the exact form of a call, open the header: an SDK has the engine's headers in `include/`, and a source tree has them in `src/engine/`. These are the rules that span several of them:

- **The services**, from `scene()` to `debugDraw()`, work in every hook and callback, and not in a constructor. Ask for them each time, as keeping one saves nothing.
- **A game gets a part of some services.** `input()`, `clock()` and `net()` (`system/script/game_handles.h`) leave out what only the engine's programs may do. `window()` is read only: the window's mode, vsync and frame cap are the player's (`setPlayerSettings()`).
- **`destroy()` waits until every behavior has run, and `loadScene()` and `restartScene()` at least until the end of the frame.** So a behavior may end its own entity or its scene. Behind the loading screen the old world plays on for some frames, unseen, until the next one is loaded, and a second call replaces the first. So once a level is won, do not call `restartScene()` when the player dies, or it is the won level that comes back.
- **`project()`** is the game's `project.json`: its name and version for a menu. `playerFile(name)` is a file of the game's own in the player's folder ([io](../io/using.md#a-games-own-files)). `choice(name)` is the player's pick of one of the game's own choices, such as its crosshair ([settings](../ui/using.md#settings)). `quit()` leaves the game at the frame's end; in the editor it stops Play.
- **Spawning.** `spawn(name, parent)` makes an entity that has only its name, so give it the rest, as by `scene().add(made, Transform{})`. `instantiate(prefab, at, parent)` builds a prefab. Both make it on this computer only: a server tells no client of it. For something that every player should see, the server calls `instantiateShared` ([networking](../net/using.md#spawning)). Under a parent, `at` is its place there, as of any child, so `instantiate(sword, Transform{}, hand)` puts a sword in a hand; with none it is a place in the world. `instantiateOn(prefab, struck, point, normal)` builds one on a surface that was hit, and `keepNewest(made, most)` keeps the newest of a prefab ([Make a prefab appear](../recipes/moving-and-acting.md#make-a-prefab-appear)).
- **`get<T>()` is for a component that must be there.** Where it is not, an error that names the entity and the component turns the behavior off, and the game goes on. `tryGet<T>()` is for one that may be missing, and gives null then. `add()` is the other way round: the component must not be there yet, and where it is, the same kind of error says so. `getOrAdd<T>()` is for one that may be there. Do not keep what any of them gives you. It may move when a T is added or removed on any entity, as by `instantiate`, so ask again.
- **Where things are.** `worldPosition()` and `worldRotation()` say where this entity stands now, with any move made in this tick, and they take another entity too, as `tryGet<T>(other)`, `get<T>(other)` and `has<T>(other)` do. `findPart(name)` and `findPartWith<T>()` find one part at or below this entity, and `findPart(root, name)` and `findPartWith<T>(root)` one at or below another, such as a row of a menu. A part that is not there is null: `setText`, `setHidden` and the listeners then do nothing, and `get<T>()` of it is an error. The log names once what `findPart` did not find. `forEachPartWith<T>(fn)` goes through every part that has a T ([hierarchy](../ecs/hierarchy.md#walking-it)). `setHidden(part, true)` hides a part with everything below it ([hiding](../ecs/hierarchy.md#hiding)).
- **The UI.** `setText`, `setHidden`, `isHidden`, `openMenu`, `closeMenu`, `topMenu` and `focusField` work on this behavior's scene, so they take no `scene()` ([ui](../ui/using.md#text)).
- **The screen.** To aim the cursor into the world or pin a label, ask `screen()`, not `window()`: in the editor the scene is not the whole window ([ui](../ui/using.md#the-world-on-the-screen)). `camera()` is the camera that the frame is seen through, and `setCamera(other)` changes to another ([cameras](../render/using.md#cameras)).
- **Networking.** A behavior that asks [the five questions](../net/using.md#the-five-questions) runs offline and online.

## Fields

One block serves the inspector, saving, copying and hot reload. A field may be a `float`, `int`, `bool`, `std::string`, a glm vector or quaternion, a `VKM_ENUM_NAMES` enum, an `EntityId`, an `AssetRef<Asset>`, a `PrefabRef`, a `VKM_REFLECT`-ed struct, or a `std::vector` of any of them; anything else is a compile error that says so. A list is saved as a JSON array, as a component's is; its row's range and tip apply to each element, and the inspector adds and removes elements. A field with the name of one of the behavior's calls, such as `axis` or `camera`, hides that call in your class, so give the field another name.

**An asset is an `AssetRef<Asset>`** (`resource/asset_ref.h`), never a string. The asset loads with the scene, and the field is its handle, as in `playSound(thud)` and `resources().tryGet(thud)`. An empty one names no asset, and `tryGet` gives null for it. A name for which there is no file is kept, so a save writes it back. **A prefab is a `PrefabRef`** (`io/scene/prefab_ref.h`), its path in the project, which `instantiate` takes. An empty one makes nothing, and the log says so. What a spawn of it uses loads with the scene too, so the first spawn reads no file. A prefab that only your code names loads at its first spawn.

**Another thing of the level is an `EntityId`,** such as the door that a lever opens. Pick it in the inspector, or drag its row from the Hierarchy onto the field. With none picked, and once the entity is gone, `findBehavior` and `tryGet` give null for it:

```cpp
if (Door* door = findBehavior<Door>(opens)) door->open();
```

**Each instance of a prefab can have values of its own** ([overrides](../io/using.md#per-instance-overrides)). In the prefab itself an `EntityId` names a part of the prefab, and in an instance anything in the scene. An instance that your code makes begins with the prefab's values, so your code also sets what lies outside it.

### Where your types live

**In your own namespace, never in `Vkm::Engine`.** A behavior is known by its class name alone, so a module with two behaviors of one name is refused, even when their namespaces differ. **A header names the engine as `Engine::`**, through `namespace Engine = Vkm::Engine;` inside your namespace, and never says `using namespace`, which would open the engine's names in every file that includes it. **A `.cpp` says `using namespace Vkm::Engine;`** after its includes.

## Time and pause

Three tick hooks, two timelines:

| Hook | Timeline | Runs | `dt` is |
|------|----------|------|---------|
| `onFixedUpdate(dt)` | simulation | once per fixed step: never, once or many times in a frame | `clock().fixedStep()` |
| `onUpdate(dt)` | simulation | only on frames where simulation time advanced | `clock().simDelta()`, always `> 0` |
| `onRealtimeUpdate(dt)` | real | every frame, paused or not: menus, unscaled timers, a key that quits | `clock().deltaTime()`, always `> 0` |

1. **Paused, `onUpdate` and `onFixedUpdate` do not run at all** - not with a zero delta. Time scale reaches both.
2. **In `onFixedUpdate`, `pressed()` reads the tick's command**, never the frame, so a press counts once however many ticks a frame has ([input](../input.md#on-the-tick)). A behavior that moves anything also asks `isSimulated()`.
3. **A behavior starts in the first frame that its world plays**, before its other hooks. While the game's own pause or a menu stops time, new ones start before `onRealtimeUpdate`, so a menu that pauses the game answers its buttons even when it is shown from the first frame ([ui](../ui/using.md#menus-that-pause-the-game)). A scene that is only open in the editor runs nothing. Under the editor's Pause, a new behavior waits for Play or Step.
4. **`destroy()` and `loadScene()` work while paused**, so a pause menu can quit to the main menu. The game's own pause outlasts a load: in the new world time stands still until one of its behaviors resumes the clock.
5. **Contact hooks run at the start of the next tick**, before its `onFixedUpdate`. By then the body's velocity has changed, so read the hit from the hook's `Collision`, not from the body.
6. **Within a frame `onUpdate` runs before `onRealtimeUpdate`**, and both see the same press: put a toggle in one of them.
7. **In `onUpdate` a moving body, or what an `Animation` moves, stands where the frame draws it**, a little past its last tick, so a camera that follows it is smooth ([physics](../physics/inside.md#drawn-between-ticks)). Steer a body in `onFixedUpdate`.
8. **`clock()` is the game's clock.** It has `setPaused()`, `setTimeScale()` and `requestStep()`, and `isStopped()` says whether a pause, a menu or a time scale of 0 stops the game's time. The game's pause and the editor's are two: resuming one never resumes the other.
9. **A world played alone begins as the player first sees it.** Its behaviors start behind the splash or the loading screen and run one frame there, as the loading waits for what they ask for. Then its time stands still until the screen begins to lift. In a network session the world is the server's and runs on behind the screen, so count a timer that the player must see by `playTime()`, a `double`: the world's seconds since the player first saw it, 0 until then and before the editor's Play, and again from 0 in each new world. In a network game each player's computer counts its own, so a clock that all share goes by [`worldTime()`](../net/using.md#predicted-state). `isCovered()` says whether a screen covers the world now. `onRealtimeUpdate` runs there too, as behind a pause, so an opening that it plays asks that first.

Not supported: per-entity time scales, a nested pause stack, pausing single systems, behaviors in Edit mode.

## Where a value lives

Where to keep a value depends on how long it must last and on who must see it:

| The value | Where it lives |
|---|---|
| What you tune in the editor, such as a speed, a sound or a prefab | A [field](#fields) of a behavior, with a `VKM_F` row |
| What changes during play, such as a cooldown, or health in a game for one player | A member of the behavior, without a row |
| What every player must see, such as health or a score in a game for several players | A component of your own that [replicates](../net/using.md#what-replicates), and is [predicted](../net/using.md#predicted-state) where the player's own press changes it |
| What the next level needs, such as the coins so far | [`carried<T>()`](#carried-state) |
| What must be there when the game is opened again, such as the best score | [A file of the player's](../recipes/saves-and-settings.md#save-a-players-progress) |
| What the player picks on a settings screen, such as a crosshair | [A choice of the game's own](../recipes/add-a-game-choice.md) |

**A component of your own is added by code.** Scenes, prefabs and the editor hold the engine's components and your behaviors, but no component of yours. Write it as a plain struct, with a reflect block if it replicates:

```cpp
// src/health.h
#pragma once

#include "base/reflect/reflect.h"

namespace Game {

struct Health {
    int hp = 0;
};

} // namespace Game

VKM_REFLECT_BEGIN(::Game::Health)
    VKM_F(hp)
VKM_REFLECT_END()
```

A behavior gives it to its entity in `onStart`. In a game for several players the server does that, and each player's computer has it a moment later. So read it with `tryGet`, which gives null until then. One that is predicted is given at every end, without the question. To tune in the editor what it begins with, give the behavior a field for that, here `fullHealth`:

```cpp
if (isAuthority()) getOrAdd<Health>().hp = fullHealth;
```

## Carried state

A load or a restart destroys the world with its behaviors, so what a game keeps from one world to the next, such as a run's time or a player's score, lives in the session: `carried<T>()` is the session's one `T`, made on first use.

```cpp
carried<Run>().seconds = m_seconds;  // before loadScene(next)
m_seconds = carried<Run>().seconds;  // in the next world's onStart
```

- **It lasts the session.** `loadScene()` and `restartScene()` keep it, in the editor too. Stop, quit and a code reload drop it. A reload plays again from the authored world, and the values' types are the module's own, so they go before the module unloads.
- **Not a static.** A static outlives Stop while the module stays loaded, so the next Play would start with the last one's state.
- **An `EntityId` does not last with it.** The next world may give the same id to another entity, so find the entity again in `onStart`.
- **It is this end's.** Nothing sends it, and a replayed tick does not roll it back, so change it where no tick replays: in `onStart`, in `onUpdate` or on the server.
- **A spawn callback reaches it** as `players.carried<T>()` ([networking](../net/using.md#what-a-player-is)).

## Random numbers

```cpp
const int   side  = Math::Random::range(1, 6);        // a whole number, both ends included
const float pitch = Math::Random::range(0.9f, 1.1f);  // any number between the two
const bool  lucky = Math::Random::value() < 0.25f;    // true one time in four
```

The calls are in `base/math/random.h`. In a game for several players the server draws what decides something, such as which enemy comes. Each computer may draw for itself what it alone shows, such as the pitch of a sound. What several ends must draw alike, such as a shot's spread, comes from a `Math::Rng` with a seed ([Predicted state](../net/using.md#predicted-state)).

## Work beside the frame

Work that takes longer than a frame runs on the engine's thread pool (`vkm_platform/threading/thread_pool.h`), as a `Batch` that the behavior holds. The batch does not copy the work, and as the behavior goes it waits for work that still runs. So declare it last, after the work and all that the work uses:

```cpp
std::atomic<bool>           m_found{false};
std::function<void(size_t)> m_search = [this](size_t) { m_path = findPath(m_from, m_to); m_found = true; };
Vkm::Platform::Batch        m_batch{m_search};
```

`Vkm::Platform::addBatch(m_batch, 1)` starts the work. `onUpdate` asks whether it is done, and then waits for it, which returns at once:

```cpp
if (m_found.exchange(false)) {
    Vkm::Platform::waitForBatch(m_batch);
    follow(m_path);
}
```

- **Wait for every batch as soon as its work is done.** The pool has a fixed number of slots, which the engine's batches and yours share. A batch holds a slot from `addBatch` until `waitForBatch`, even when its work is over. When no slot is free, a new batch runs only once you wait for it, on the thread that waits, and the engine's own loops run on one thread.
- **Put many pieces of work in one batch.** `addBatch(m_batch, count)` calls the work once for each index below `count`. So one behavior that finds the paths of a hundred walkers holds one slot. With a batch in each walker, they would hold a hundred.
- **Tell long work to stop in `onDestroy`,** by a flag that it reads, because the behavior goes only once its work has ended, and the frame waits for that.
- **Read the result only once the work says that it is done.** Here the work sets `m_found` last. The work itself must not touch an entity, an asset or an event. A build with asserts, which is any but a shipped game, stops at work that changes the scene or sends an event.
- **Do not use `addTask`.** Nothing can wait for such a task, so a reload could unload the code while it runs. A thread that the game starts itself must end in `onDestroy`.

For a loop over many things, `Vkm::Platform::parallelFor(count, fn)` shares the loop between the threads when that is quicker, and returns once all of it is done. The body writes only what belongs to its own index. It creates and destroys no entity, adds and removes no component and sends no event: collect what to do, and do it after the loop ([threading](../core/threading.md#the-rules)).

## The gameplay module

The engine holds no gameplay: **the project brings its code**, built into `game.dll` / `libgame.so` in its own `bin/` ([building](../tools/building.md#build-and-run)). The shared libraries of others that it uses lie beside it ([Bring a library](../recipes/bring-a-library.md)). The editor, the runtime and the server load it the same way. A module has up to three functions that they call (`system/script/module/module_entry.h`). `VKM_GAME_MODULE()` writes the two that are required. A networked game writes the third itself, marked `VKM_MODULE_ENTRY`:

| Entry | Required? | Purpose |
|-------|-----------|---------|
| `vkmModuleEngineVersion` | Yes | The engine version the module was built with; another one is refused, as it may lay out its types in another way |
| `vkmRegisterBehaviors` | Yes | Registers every `VKM_BEHAVIOR` |
| `vkmSetupNetwork` | Optional | What a joining player is given ([networking](../net/using.md#what-a-player-is)) |

### Hot reload

The editor reloads a new build on its own ([editor](../editor/using.md#projects-and-builds)). During play it stops, swaps the module and plays again. Every behavior is made again from its fields, so `onStart` runs again.

- **Nothing that the running game changed survives a reload**: not a member, a component or a static, nor what the game carries ([carried state](#carried-state)). Play begins again from the scene as you made it. Only what the game wrote to [a file of its own](../io/using.md#a-games-own-files) is still there. To come back to one place quickly, give a behavior a field that says where to start.
- **A field or an enum's value that the new build no longer has is named in the log**, once for all entities. The field's value is gone, and an enum takes its default.
- **Assets made in `onStart` need no check**: `resources().add` replaces the asset that has the same name.
- **A reload that fails is reported**, and play stays stopped. The module that ran stays loaded, so you can play the old build. Only when two behaviors of the new build share a name does the old one go too: the scene then keeps its behaviors as text, until a build that loads.
