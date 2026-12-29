# Inside scripting

This page says how the engine runs a game's behaviors, and how it loads, swaps and lets go of the library they are in. Read it before you change when a behavior runs or what it may ask for, or when a reload goes wrong. What a game writes is in [Behaviors in a game](using.md).

## BehaviorSystem

**A tick** is `BehaviorSystem::fixedUpdate`. It starts new behaviors, and then gives the behaviors the contacts of the last live tick, so one made in that tick hears its first touch. Then it runs each one's `onFixedUpdate` and then its `after()` calls that are due. Then it counts down `destroyAfter()`, and destroys what `destroy()` was asked for.

**A frame** is `BehaviorSystem::update`. If simulation time moved, it starts new behaviors and runs `onUpdate`. Then it runs `onRealtimeUpdate`, and destroys what was asked for. When no simulation time passes although the world plays (`Clock::isWorldPlayed`: the host plays it and it is whole), the `onRealtimeUpdate` pass starts new behaviors instead.

`destroy()` waits for the end of a pass because the entity may own the very `ScriptComponent` that the pass is walking. In a pass, entities run in the order of their slots, so the order depends on the world and not on its history. A replayed tick runs only the behaviors of what this end simulates, and starts none: it runs again a tick that ran live, and would drop what an `onStart` asks for once.

`onDestroy` runs when an entity is destroyed, as the system observes the `Scene`. The behaviors are freed when the pass ends, because an entity may be destroyed from a hook of its own. It also runs from `endWorld()`, when a scene is replaced (`WorldEnding`) or the editor stops or restarts the game, and from `endSession()`, as the editor opens another project, at a hot reload and at shutdown. Both empty the queues of entities to destroy, because in the next world the same id may name another entity. `endSession()` also drops what the game carries (`FrameContext::carried`), whose types are the module's, and so does the editor's Stop.

Hooks and `subscribe()` listeners run guarded: what they throw goes to `reportError()`, and a hook that throws also disables its behavior. A behavior's calls read the session's `FrameContext` and queue requests through a `BehaviorContext`, which the system binds before `onStart()`. To let behaviors ask for something new, add a call to `BehaviorBase` beside the others.

`loadScene()` and `restartScene()` only ask. `SceneChange` (`core/frame/arrival/scene_change.h`) does the work, and `Engine::frame` calls it after the frame's stages. It reads the new world off the frame and builds it under the loading screen, as much in a frame as the frame's other work leaves room for ([work ahead of need](../core/work-ahead-of-need.md)). Then, in one frame, it ends the old world (`WorldEnding`) and swaps the worlds. A load that fails ends no world.

## ScriptComponent

`ScriptComponent` (`ecs/component/script/script_component.h`) holds an entity's behaviors. A behavior whose type no module registered is held as text (`UnknownBehavior`), with the entities that it names beside it (`HeldJson`), and a save writes it back unchanged. So a project whose module did not load loses nothing. When a module is loaded, the log names each type that it lacks, once for a file and once for a reload.

A copy of the component holds new behaviors with the same authored fields, none of them started (`BehaviorBase::clone`). The editor relies on this when Play sets the authored world aside and when an undo step keeps an entity. The component saves under `"Script"`, each behavior by its registered name and its fields ([io](../io/inside.md#componentserializer)). An asset field loads with the scene through `BehaviorFieldVisitor::assetField`.

## Loading the module

`ScriptModule` loads a **copy** of the module (`DynamicLibrary::loadCopy`), so a build can overwrite the original while a program holds it. A packaged game (`Roots::isPackagedGame`) loads the original, as nothing rebuilds it. A load ends in one of three ways (`ModuleLoad`): loaded, missing or refused. A missing module is a project that is not built yet, and its path is kept so that the first build is picked up. The runtime and the server stop on anything but loaded. The editor opens the project either way.

`ScriptModule::reload` checks that the new build opens, matches the engine's version and has its entry before it touches the running one. A build that fails there leaves the running module as it was. Two behaviors of one name show only once the new module registers them, when the old one is gone, so such a build leaves the behaviors held as text.

Under GCC every module is compiled with `-fno-gnu-unique` (`vkm_gameplay_module_options` in `cmake/gameplay_module.cmake`). Without the flag, GCC marks some statics as unique in the process, and a fresh copy of the module would use the old one's.

## Unloading a module

Nothing may still point to the module's code when the module is unloaded. First `BehaviorSystem::endSession` ends what each behavior subscribed to, and drops what the game carries. Then `ScriptModule::releaseRegistrations` drops the behavior factories, the functions of the wire schema, the session's spawn callbacks and every event bus without a listener.

Storage can point to the module's code too, because a `SparseSet<T>` carries the vtable of the binary that made it. So:

- **`Scene::clear` destroys the component sets and does not only empty them**, so the sets that a load makes are the engine's. A component of a type that only the module declares does not outlive a Stop.
- **`ResourceManager` makes the slot of every asset kind when it is constructed or cleared**, in `vkm_core`, so the assets that an `onStart` adds land in storage that the engine made.
- **A clip's samples are made in `vkm_core`**, and the editor stops every voice before it unloads a module.
- **No worker runs the module's code**: a behavior's batch waits for its work as the behavior goes, and a program ends its thread pool before its module goes ([threading](../core/threading.md#the-rules)).

## Key files

[Script](../script.md#where-the-code-is) names the folders and the headers to start with. Beside them, under `src/engine/system/script/`: `behavior_registry.h` (name to factory), `behavior_field_visitor.h` (the visitor that the inspector and the serializer share) and `scene_script.cpp` (the scene format's Script row). The loader of a module is `modules/vkmPlatform/vkm_platform/process/dynamic_library.h`.
