# Using the editor

What you can rely on in the editor: how the view, Play, prefabs, assets and settings behave, and what happens after a crash. Read it once you have opened a project.

`vkm edit` starts the editor. Its menus, its tips and **Help > Keys & Mouse** say what each control does, so this page does not list them.

The item of a window in the **Window** menu, or its key, brings that window to the front, and hides it only when it is there already. The Console's item never hides it.

## The view

The editor looks through an eye of its own, which is not an entity. So flying around changes nothing that is saved, and a scene needs no camera to be edited. The bar over the view can look through any camera of the scene instead, without changing it. The editor remembers where you looked in each scene.

- **Frame** (F) brings the selection into view, or everything when nothing is selected, whatever its size. It never turns the view, so a look from above stays one. The wheel, a pan and where a new entity is placed follow what you framed, so a ring and a landscape are worked on alike. **G** hides the grid and shows it again.
- **The axes in the corner** turn the view: a click on an end looks along that axis, at the selected entity or, with nothing selected, at what is in the middle of the view. The view is orthographic until you turn it.
- **View > Show**, which the eye on the bar over the view opens too, says what the view draws beside the game: the markers of lights, sounds and decals, the colliders, the bounds and the rest. Everything is on until you turn it off, one kind at a time or together with **All**, and the editor remembers it for each project. A detail, such as how far a lamp reaches, shows only for what is selected. What you select shows its own marker and shapes even when their kind is off, unless **All** is.
- **The game's screens stand faint** over the scene until you work on one. Select a canvas or a part of it in the Hierarchy, or double-click one of its controls in the view. It then shows in full over the others, and a click takes its controls. A click goes through a faint screen to what is behind it. Select something else, or nothing with Escape, and the screen is faint again. While the game plays in the view, and while the editor is hidden, every screen shows as the player sees it.
- **Set as Main Camera**, on the Camera card, says which camera the game starts on.
- **The eye and the lock** on a row of the Hierarchy hide an entity in the editor, or keep clicks off it. The eye hides everything under the entity too, its lights and sounds with its meshes, and in Play as well while the editor shows. Both last until you open another scene or close the editor. They are never saved. To hide an entity in the game, add a `Hidden` to it ([hiding](../ecs/hierarchy.md#hiding)).
- **These reach the whole selection, as one undo step:** **Duplicate**, **Delete**, **Group**, **Unparent** and **Drop to Ground**, a drag of the gizmo (the handles on the selection) or of a UI element's rectangle, a value edited in the Inspector, a component or a behavior added there, a component removed, and a drag in the Hierarchy. A row that is not selected is dragged alone. A list, a field that names an entity, the name, a `Ragdoll` and a behavior's values change on the active one alone.
- **Selected UI elements are dragged by the body of any of them,** with every tool but Select, and an edge or a corner of the active one resizes them all. A press that drags nothing is a click, so it selects the element under the pointer alone.
- **An edit in the Inspector gives the others only the number you changed.** A new X for five buttons leaves each its own Y. The two ends of a range go together, and so do the red, green and blue of a color you pick. Type the number that the active one already has, and the others line up with it. A new rotation turns each by as much instead.
- **A color's swatch and hex code are what the screen shows.** What is saved for a light, a material or an effect is linear light, and the picker's R, G and B are those numbers: `#808080` is 0.216 there. A color of the game's UI is saved as the screen shows it, so it is 0.502.
- **Alt-drag** with the gizmo drags a copy and leaves the original, as one undo step.
- **The box in the middle of the Scale tool's handles** scales all three axes alike. The other three follow the entity even while the space is World, because a `Transform` scales along its own axes only.
- **Scaling an entity scales the parts of its collider too,** in the same step, because physics does not read the scale of a `Transform`.
- **Fit to Mesh and Make Mesh Collider** put the shape where the mesh is drawn, with the place, the turn and the scale of the mesh's node. A mesh part has no turn of its own, so for a node that is turned the editor offers only Fit to Mesh.

## A play session owns the scene

Play runs the game on the scene as it stands. Stop puts the scene back as Play found it, with every entity under its own id, and gives you back the undo history. What is selected stays selected, unless the game loaded another scene. Neither Play nor Stop writes to the project. While a session runs:

- **Save is refused,** because it would write a scene that the game has changed. What was unsaved as Play began is kept [against a crash](#unsaved-changes-outlive-a-crash).
- **Undo reaches only what you did in the session.**
- **Stop restores the scene, its materials and its terrains, and no other asset.** A mesh, a texture, a clip or a sound that the game's code changes stays changed.
- **Stop restores the render settings and the sound volumes** that the game changed, such as in its settings screen, or you in **Window > Render Settings**.
- **What you copy while playing can be pasted after Stop,** a component or whole entities. So tune a value while the game runs, copy the component from its card, stop, and use **Paste Values**. Copied entities can also be pasted into another scene, where they keep their place, but refer to nothing that was not copied with them.

**The view is the game's while it plays.** With the pointer over it, the keys go to the game. Only Toggle Editor (F5), Play and Stop, Pause, and Eject still belong to the editor. **Eject** (F8) gives you the editor's view back: the game goes on, but hears no key. Until then no tool, marker, shape or grid of the editor is drawn over the game, so you see what will ship. What you turn on under **View > Show** in the meantime, such as Colliders, is drawn over it, and that choice is remembered apart from the one for the editor's view. **Pause** frees the cursor that the game holds, and Resume gives it back. The speed in the play bar multiplies the game's own.

## Prefabs

A prefab is an entity, with all under it, kept in a file to be used many times. A scene stores an instance of one as a reference, a place and its overrides, which are what you changed in this instance ([Prefabs](../io/using.md#prefabs)). So what you do inside an instance means what it looks like, or is refused:

- **Duplicate and Paste** make another instance of the prefab, with the same overrides and additions. When you copy a joint together with the crate that it holds, the new joint holds the new crate.
- **A value that you change is an override of this instance,** in a behavior as in a component. A field can also name another entity, such as the door that a lever opens: pick it from the list, or drag its row from the Hierarchy onto the field. **Revert to Prefab**, in the menu of the field's name, takes an override back.
- **You can add an entity to one instance:** create it there, or drag it onto a part in the Hierarchy, which then shows it with a plus. The scene keeps it for this instance alone, until **Apply to Prefab** gives it to every one.
- **Moving a part of the prefab is refused.** The root can go anywhere, and so can what you added.
- **Add Component inside an instance warns you.** The new component belongs to the prefab only once you use **Apply to Prefab**. An Apply from another instance of the prefab takes it away. To give one instance a component of its own, add an entity that has it.

**Save as Prefab** writes the selection into a new file of the project's `prefabs/` and makes it an instance. Of an instance it makes a second prefab, and the first stays as it is. A field that names an entity outside the prefab stays as it is in this instance, and no other instance gets it. An instance that you place from the Assets window has the turn and the scale that the prefab's root was saved with.

**To edit a prefab, change an instance and use Apply to Prefab** on its **Prefab Instance** card. Every other instance in the open scene then takes the change and keeps its own overrides and additions. They take the name of the root too, but not its place. Undo takes an Apply back, in the prefab's file too. The card also takes the overrides back (**Revert All**), or turns the instance into plain entities (**Unpack**).

Save as Prefab and Apply to Prefab also save the materials and the terrains that the prefab uses, and leave every other unsaved change as it is. An undo of either brings back the prefab's file as it was, and leaves those of the materials and the terrains. A new prefab's file goes, but not while a saved scene names it. A file that another program has changed since stays as it is, and the editor says so.

## Assets

**The Assets window lists the project's assets.** It shows what is loaded, and, dimmed, what is not. Using one loads it, and a scene saves what it uses by name. A double-click on a mesh, a texture, a material or a clip opens it in the [asset window](cards-and-previews.md#asset-editors), and one on a terrain opens the Terrain window.

- **"In use"** counts what saving the scene would name, and what other assets hold, such as the maps of a material or the layers of a terrain. A file read for two uses, such as a color and a normal map, is one tile, in use while either is. **Select Users** selects the entities that use an asset.
- **Deleting an asset asks first, because there is no undo,** and it clears the undo history.
- **Rename File**, in the menu of a tile, changes the name in every file of the project that names it, as one undo step. Give a path, and it moves the file too. Some files [keep their name and place](../pipeline/importing.md#cooking). **Delete File** is refused while anything names the file, and while a file that may name it does not read. Both wait until you stop the game. A prefab's tile has both too, and a prefab stays under `prefabs/`.
- **Import** copies a file into the project's `assets/` and [cooks](../pipeline/importing.md#cooking) it while you work on. You can drop the file on the window, or browse to it. An image imports as a color. Data maps and normal maps come with their model, or through a material's slot, which knows what they are ([How an image is read](../resource/using.md#how-an-image-is-read)).

## Creating

**Entity > Create** places a new entity where you look: on the first surface at the center of the view, else on the ground, else ahead of you. At a wall, or at the side of a shape, it stands in front of it, and on the floor when that is near. Under a ceiling it hangs. An asset or a prefab that you drop into the view goes to the cursor by the same rule. A lamp and a spot hang above it, [where they light it well](../recipes/light-a-scene.md), or lower under a low ceiling. A spot shines straight down. A water lies a little over what is below it. A camera takes the view's own place and direction. A terrain and a sea stay at the origin. **Create > UI** makes the engine's own controls ([the controls](../ui/using.md#the-engines-controls)). A control goes on the canvas or the element that is selected, else on the scene's first canvas that shows. When there is none, a canvas is made in the same step.

**All basic shapes share one material,** and all cubes one mesh. They are the engine's own files, copied into the project the first time a scene uses them ([The engine's own files](../pipeline/importing.md#the-engines-own-files)). To give a shape a material of its own, use **Duplicate** on the Mesh card, or **New** in the Assets window. The next save writes it into `assets/materials/`. A material that is part of a model cannot be changed, so the card then has **Edit a Copy** instead, which gives the entity a `.material` of its own and opens it.

**Create > Effects** has four that are ready-made: a campfire, a torch, a plume of smoke and an explosion. Each is a prefab with the pictures and the sounds that it needs, copied into the project's `prefabs/effects/` the first time you create one. So a change to the copy shows in every campfire of the project, and [a behavior can place one](../recipes/moving-and-acting.md#make-a-prefab-appear). The explosion plays once and is gone.

## Settings

- **What belongs to the scene** is the **World** row at the top of the Hierarchy: the sky, the weather, the acoustics, the waves, the baked light and the physics. It is saved and undone with the scene.
- **How the project draws** is **Window > Render Settings**, and the rest of `project.json` is **File > Settings...**. Both change the open project at once, and each edit is a step of undo. **File > Save** writes them with the scene. An edit made in **File > Settings...** while playing stays after Stop, and undo does not reach it then. **Preview Tier**, at the top of Render Settings, shows the scene as a player who chose that quality tier sees it, until you play or close the window.
- **How you like the editor** is **Edit > Preferences**: how the camera feels, the snap steps, the keys. They follow you across projects. Undo does not reach them, so **Reset to Defaults** there asks first. The shading, the grid and the place you looked from are kept for each project, in your own folder and never in the project's.

## Unsaved changes outlive a crash

While a scene or the project's settings have unsaved changes, the editor keeps a copy of both in your own folder. It writes the copy once a minute and as Play begins, so a crash takes at most what you did since. It removes the copy only when all of the changes are saved, or when you give them up. When you open the scene after a crash, the editor offers to **Recover** it, with the terrains, the materials and the project's settings that changed with it. The settings come back as one step of **Undo**. A terrain or a material that you made after the last save comes back as a file of the project.

As the project opens, a message names each other scene that has such a copy: open the scene to recover its changes. A scene that had no file yet is offered as the project opens, and by **File > New**. So is one whose file was renamed or deleted since. Once recovered, it has the name that it had.

**The files of the project may have changed since the editor that crashed read them,** by a colleague's change or by a save of yours. **Recover** then says how many, and the Console names them, because your next save writes over them.

**The copy stays until you answer.** If you cancel the offer, it comes again the next time, even when you have saved the scene meanwhile, because that save has nothing of the copy in it. Your new changes get a copy of their own. When some assets cannot be brought back, the editor says how many and in which folder they are, and the Console says why. The copy then stays, and is offered again.

**Your settings are written as Play begins**, as a project opens and as the editor closes: the preferences and the keys, the projects and scenes you opened lately, and where you looked in each scene. So a crash of the game takes none of them.

## A file that changed outside the editor

A save does not silently write over another program's change. It refuses a scene or a `project.json` that changed on disk since the editor read it, and says so. **Apply to Prefab** does the same with a prefab. Do it again to write over the file, or open the scene or the project again to take the file's. A material or a terrain that changed outside is read again at once. When you have changed it too since you opened the scene, saved or not, a warning names the file. One **Undo** then brings back what you had, and the next save writes that over the file.

## Projects and builds

With no project open, the editor shows the examples that you can copy and the projects you opened lately.

The editor runs the [commands of `vkm`](../tools.md#the-command) for you: **File > New...** runs `vkm new`, **File > Build** runs `vkm build`, and **File > Package Game...** runs `vkm package`. Their output is in the Console, in its **Build** view, and **Stop** there ends one that runs. When a build succeeds the editor loads the new code, and in a play session the game starts again with it.

A project made for another minor release of the engine is not opened before the editor asks you. **Update and Open** moves it to this engine with `vkm update` ([Your first project](../getting-started.md#your-first-project)).
