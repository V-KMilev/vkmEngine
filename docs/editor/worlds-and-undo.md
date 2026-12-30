# Worlds and undo in the editor

How the editor opens a project, swaps one scene for another, plays the game and puts everything back, and how each change becomes a step that can be undone. Read it before you write code in the editor that changes the world.

Two ideas carry all of it. Whatever replaces the world comes in through one door, which asks about unsaved work. Whatever changes the world goes into one history, as a step.

## Opening a project

The editor opens the project named on its command line as it starts, and any other from its File menu. Both go through `ProjectController::open`, whose declaration lists the steps and their order. A project that this engine cannot open is refused before anything of the old one is closed. When it was made for another minor release, the editor offers to update it (`UpdateProjectDialog`).

The entry scene opens as in every host, through `SceneChange` under the loading screen. One that does not load gives the default scene, with an error ([when a project will not open](../app.md#when-a-project-will-not-open)).

**Work on the project's files ends with the project.** Imports, cooks and the look for files that changed on disk are jobs of `EditorCook` (`session/asset/editor_cook.h`), which runs them in order on a thread of its own and belongs to the `ProjectView`. When a project closes, the editor waits for the job that runs and gives up those behind it, and the log names each. Nothing that they leave reaches the next project. Make new slow work on a project's files a job there. It reads the project from `AssetFolder::project()`, and needs no check of its own.

**The windows that show the project end with it too** (`ProjectWindows`): its dialogs and their file pickers, its panels, the asset window, and what was requested of them and not drawn yet. Another project can open while a dialog is up, as it does when `vkm new` ends, and an answer meant for the first must not reach the second. So a window that names anything of a project is one of these. `EditorSystem` holds the others: the Console, Preferences, the question about unsaved work, and the dialogs that make, open or update a project.

**A save does not write over a file that changed on disk without a word.** The scene, `project.json` and a prefab are refused once (`mayWriteOver`, `session/asset/asset_writes.h`): the first save or Apply says that the file changed outside the editor, and the second writes over it. For a prefab, the file is compared with the one that the applied instance was built from (`PrefabInstance::fileHash`). A refusal does not count as reading the file. So Recover still names the scene's file as changed, and an instance that an undo brings back is built from the prefab's file as it is now.

A material or a terrain that changed outside is read again, not written over. Before a `.material` or a `.terrain` is written, `fileStateOf` says whether the file is still the one that the asset was read from or saved as. It compares the key of the file and not a row, because a file whose cook failed has no row. When the asset was changed in the editor too, the save names the file and the scene stays unsaved, and the next look at the files reads it. When the asset has an unsaved edit, or the history holds a step of it, the read is a step of undo as well, and a warning names the file (`EditorCook::reloadChanged`). So every step finds the asset as it left it, and none puts old values into the new file's. What the undo of a read brings back are edits of the new file, so a save writes them. A file that does not read waits until the person mends or deletes it, and the save says so. The editor does not look while a game plays, so a save just after Stop can meet such a file.

## World changes

A world change replaces the world, or ends the play session on it: a new scene, another scene or project, Recover, Quit, Stop, a game's restart, Reload Code. Code that wants one only requests it, so no change can forget to ask about unsaved work:

```cpp
state.shell.changes.request(WorldChange::Open, path);
```

`WorldChanges::resolve` does the first change that waits, once a frame, before the ImGui frame. It asks about unsaved work first, when the change would throw some away.

- No request is refused. The changes wait in a queue, and one that waits already is not queued twice, so a held key cannot pile up prompts.
- Quit goes first. It takes the place of a change that waits at the prompt, so only one question is asked.
- While a world is on its way in (`SceneChange::replacing`), a change waits until it is there, whoever asked for either. So the world, the project and the module that the load belongs to stay until it is done. Only a Quit that writes nothing goes ahead.
- A change stops the play session first, so it acts on the scene as you made it and not as the game left it. Quit does not need to. Opening a project stops the session only once it is known that the project can be opened. A game's restart plays the scene as you made it again, and keeps what a shipped game keeps through a restart: what the game carries and the player's choices (`PlaySession::restart`).
- While a change waits that will end the session, the game is paused (`WorldChanges::pauseGameForChange`), but not while the question about unsaved work is up.

**A copy against a crash belongs to one scene** (`SceneRecovery`): to the scene's file, or to the project's scene that has no file yet. The project's unsaved settings are in it too. It is removed only when the project holds all that is in it, or when the person gives it up, with Discard or with Don't Save. An editor claims its copy for as long as it runs (`SceneRecovery::claim`), and the system ends the claim of one that crashes. So a copy that is there when its scene opens, and that nobody claims, was left by a crash. On a disk that takes no locks nobody can tell, and every copy counts as left. The editor offers it each time until it is gone, and names the scene as the project opens with another one (`SceneSession::warnOfOtherCopies`). The copy of the new changes gets a name of its own (`SceneRecovery::freePath`). Play makes one before the game takes the world (`SceneSession::leaveCopy`). While the game plays, only the project's settings go into it, as soon as an edit of them is over, because Stop drops every other one. When Play began with nothing unsaved, they get a copy of their own, with the scene from its file.

Beside a copy is what it was made from (`SceneRecovery::Source`): the hash of each file as the editor had read it. So Recover can name the files that changed since (`changedSince`). The project's settings are there as saved and as edited. Recover carries that edit over to what `project.json` holds now (`withEdit`), as one step of undo. So what the file got since stays, and Undo gives its settings back. The copy of a scene that has no file, because it was never saved or its file is gone, is offered as the project opens. `SceneRecovery::isUnsaved` compares the bytes of the copy with the project's files, and never their times.

**Opening a scene starts clean.** It makes a new `Document` ([the editor's state](inside.md#the-editors-state)), because an entity's id means nothing in another world. The scene loads as it does in the runtime, under the loading screen (`SceneChange::open`). The assets that both worlds use stay loaded, and one that was changed is read again. When the file cannot be read, the old world stays as it was.

**Stop puts back what Play found.** `PlaySession` starts, pauses and stops the session. `PlaySnapshot` holds the world as Play found it: the scene under the same ids (`Scene::copyFrom`), the value of each material and each terrain, and the handle of every asset.

- Play puts the undo history aside (`CommandStack::park`) and starts an empty one. The game runs on the world itself, not on a copy, so nothing is loaded again.
- Stop puts the copy back (`SceneSession::restore`). Each changed material or terrain gets its value back in place (`ResourceManager::swapValue`), with the key of the cooked file that it came from, and marked as read if it was. So every handle in the history still names it. The assets that play added are dropped.
- When the game loads another scene, the assets that Play found stay loaded (`SceneChange::retainAssets`).

## Undo and redo

Every change goes through a `Command` that holds the value before and the value after. The caller has already made the change, so pushing the command records it. The stack belongs to the `Document`.

**The UI changes the world only through the history: a write around it does not compile.** The UI reads the world as a `const Scene&` (`EditorCoreContext::world`). It writes through `EditScope<T>` for the value of a component, and through the actions (`actions/`) for the rest, and both push the step. The frame's scene can be written to, so one UI file reads it, `src/editor/chrome/editor_system.cpp`. The docs suite fails on any other that does. The value of an asset is not the world: the material window and the terrain tools push steps of their own.

- **The value of a component** goes through `EditScope<T>`, opened in each frame of a gesture, or `editStep<T>` for a step that joins others (`undo/component_edit.h`). Each makes a `ComponentEditCommand<T>`, or a `ScriptEditCommand` for the behaviors. On an entity that a prefab brought, a `PrefabOverrideCommand` with the overrides before and after joins it as one step. They cover every row of the scene format (`VKM_SCENE_COMPONENTS`), so a new component needs nothing here.
- **Only a Revert reads a value from the prefab's file** (`Prefab::reloadComponent`), and its step too holds what was there before and after. An undo that read the file would lose what names a part that is deleted at that moment.
- **Everything else** has its command: `undo/component_commands.h`, `script_edit_command.h`, `entity_commands.h`, `asset_commands.h`. `CompositeCommand` makes several commands one step. `CommandStack::beginGroup` gathers what several actions push into one, and `dropGroup` takes all of it back, so an [AI agent](agents.md)'s call is one step or none.
- **The project's settings** go through `editSettings` (`undo/settings_edit_command.h`), which gives the session what a page of Project Settings or Render Settings changed. Its step writes only the fields that the edit changed.
- **A gesture is one step.** `push` merges into the top step only while the gesture is open. A gesture begins with its first push. One whose step is pushed at its end, such as a stroke of the terrain brush, begins with `CommandStack::beginGesture`.
- **A step that could not be undone or done again leaves the history** (`Command::refused`), such as the rename of a file that is in the way, so it does not hold back the steps before it.
- **The history says whether the scene is saved** (`CommandStack::markSaved`, `isDirty`). A change that no step holds keeps the scene unsaved (`markChanged`). A step of the project's settings leaves it as it was (`Command::changesScene`), because `project.json` holds them.

**The history has a memory limit, not a number of steps** (`CommandStack::HISTORY_BYTES`), because a step of a large terrain holds many thousand times what a moved entity does. The limit is a sixteenth of `LEAST_MEMORY`, the least memory the editor is made for ([features](../features.md#tools-and-platforms)). It leaves room for a dozen edits of the whole of the largest terrain. When a new step takes the total past the limit, the oldest steps go, and the log says so once. The history that Play put aside counts too. The newest step is always kept, whatever it holds.

The rules that every command keeps:

- **What a step destroys, it takes out of the scene** (`SubtreeSnapshot::extract`). The slots then wait for the undo (`Scene::shelve`): no entity made since gets one, though its own step has left the history or a game in play made it. So a step that destroys with `Scene::destroyEntity` could not always be undone.
- **A step names its entity by id.** An undone delete brings each entity back under its own id (`Scene::revive`), so every reference to it is right again. A game in play changes its world outside the history, so a step that finds its entity gone is skipped, and the log says so (`skipStep`).
- **Save as Prefab and Apply to Prefab are one step with the file** (`writePrefab`, `actions/prefab_actions.cpp`). It holds the file's text and every instance of the prefab, as they were before and after, because an Apply takes parts away and gives new ones. The undo writes the old text back, or deletes a file that was new. A file that is not as the step left it stays, as does a new one that a file of the project names, such as the scene once it is saved.
- **An instance that comes back is built from its prefab as the file is by then** (`EditorActions::undo`), under the ids it had, because another program may have written the file since the step. The steps that put a component of a rebuilt instance back whole, such as an edit of one or an added behavior, are dropped (`Command::restoresBuild`), because what they put back is the old build. The overrides themselves stay. An instance whose file cannot be built stays as it was.
- **What comes back into an instance is a part of it only while its prefab has it** (`Prefab::definesEntity`). Else it comes back as something that was added to this instance, which the scene stores.
- **Only the top step takes a merge.** So an edit of two things in one frame pushes one `CompositeCommand`.
- **The value of an asset goes back through `ResourceManager::swapValue`,** which moves the version that previews compare. A brush's stroke puts back only the part of the terrain that it touched, through `edit` and `commit`. The step says which asset it changes (`Command::changesAsset`), so that a file that changes outside is read as a step after it.
- **A step says how much memory it holds** (`Command::bytes`): its object, and every array it holds, by capacity, such as a grid or a set of components. Text is not counted, other than that of a prefab's file, nor what a component owns outside itself, such as the parts of a collider, because both are small.
- **A cache over the world compares one stamp** (`WorldStamp`): the scene's epoch, the history's revision, and the resource manager's, which also moves for an added asset ([versions and revisions](../resource/inside.md#versions-and-revisions)). It works again only once the world has `settled`, which is never while a gesture is open, nor in a play session, where the world changes outside the history. The count of who uses an asset (`AssetUsers`) works again for another world too, settled or not.

## Key files

- `src/editor/session/world_changes.h` - `WorldChanges`
- `src/editor/session/project/project_controller.h` - `ProjectController`
- `src/editor/session/scene_session.h`, `play_session.h`, `play_snapshot.h` - the sessions
- `src/editor/undo/component_edit.h` - `EditScope`, `editStep`
- `src/editor/actions/transform_drag.h` - `TransformDrag`, the gizmo's drag and its one step
- `src/editor/actions/ui_rect_drag.h` - `UIRectDrag`, the drag of the selected UI elements' rectangles
