# Inside the editor

How the editor is built: where its code is, who owns its state, what happens in its frame, and what it tells the engine. Read it before you change the editor, and read its last rules before you send the change.

Three pages go on from here: [Worlds and undo](worlds-and-undo.md), [Cards and previews](cards-and-previews.md), and [AI agents](agents.md).

`EditorSystem` is the system of the Editor stage, after Render, so its windows are drawn over the finished scene. ImGui, the UI library, lays them out and draws them. `EditorSystem` owns the panels, the layout, the editor's state and the reading and writing of scenes. It is the one system that holds others ([architecture](../core/architecture.md#what-everything-else-stands-on)). Panels change the world through `EditorContext` (`ui/editor_context.h`), never through each other.

## Where things are

There are two libraries with one include root, `src/editor/`. The core, `vkm_editor_core`, is what the editor is: its state, its history, its sessions and its table of actions. It links no ImGui, so it compiles and is tested without a window. The UI, `vkm_editor`, draws it. The UI includes the core, and never the other way round ([the layer order](../core/architecture.md#the-layer-order)).

| Directory | Holds |
|---|---|
| *(root)*, core | `EditorState` and its four parts, what they hold (`Selection`, `Toasts`, `Requests`, `Preferences`, the clipboard), `EditorCoreContext`, the words that the UI shows (`window_names.h`, `entity_labels.h`), the work that goes on behind (`Activity`), the lines of the log (`LogTail`), the settings' files |
| `actions/`, core | what the menus and keys do: the table of commands (`editor_commands.h`), creating, copy and paste, prefabs, assets and edits of the selection |
| `undo/`, core | `Command`, `CommandStack`, the commands and the prefab overrides |
| `session/`, core | the scene's session, Play, the queue of world changes, the copy against a crash. `project/` has the open project and its builds, `asset/` the project's files. |
| `input/`, core | the keys and `InputOwnership` |
| `agent/`, core | what an AI agent can do in the editor, and how it gets in |
| `chat/`, core | the conversation of the AI Chat window, and the agent's program |
| `terminal/`, core | a program that runs in a terminal of the editor's own, and what that terminal shows ([below](#the-terminal)) |
| `view/`, core | the editor's view: `CameraControllerSystem`, `ViewFraming`, `ViewPlacement`, the pick by triangle |
| `ui/`, UI | the widgets, the look (`style/`), dialogs, the file picker, the Create menu, `EditorContext` |
| `preview/`, UI | the pictures of assets and their caches |
| `overlays/`, UI | what is drawn over the view: the strips, the notices, the brush, the gizmo (`gizmo/`) |
| `asset_editors/`, UI | the asset window, and the editors of the kinds that have one |
| `panels/`, UI | a panel each. The Inspector's cards have a file for each heading of Add Component. |
| `chrome/`, UI | `EditorSystem`, the start screen, the menu bar and the play bar, the status bar, the toasts, the layout, the dialogs |

`tests/editor/` tests both, without a window or a graphics card. `Desk` holds what `EditorSystem` gives its panels, and `Pointer` runs ImGui, so a test draws a panel or a dialog and clicks in it as a person does (`tests/editor/desk.h`). A rule that needs no ImGui belongs in the core and not inside a panel, because a test can then call it.

## The editor's state

`EditorState` has four parts, one for each lifetime. A part is replaced whole when the thing it describes is, so no code keeps a list of members to clear:

| Part | Lives as long as | Holds |
|---|---|---|
| `Person` | the person, in every project: `editor_user.json`, and the layout in `imgui.ini` | the preferences and keys, which windows show, the tool in hand, the recent projects |
| `ProjectView` | the open project, for this person | `project.json` as it was saved, the shading and the grid, View > Show, the viewpoint in each scene, the cook (`EditorCook`), the offer to recover a scene, the windows that show the project (`ProjectWindows`) |
| `Document` | the open world, and Play keeps it | the world's file, its history, the selection, the eye and the lock, the copied component |
| `Shell` | this run | the toasts, the requests, the world changes that wait, the brush, the copied entities |

Project Settings and Render Settings edit the project that the engine runs on (`FrameContext::project`), each edit a step of undo (`editSettings`). The editor keeps only the saved copy, to know what is unsaved.

## The frame

**Before the ImGui frame opens,** `EditorSystem::beginFrame` looks after the work that goes on behind: the reload of the gameplay module, the cook, the build and the copy against a crash. Then it does the first of the world changes that wait. A scene that loads is swapped in after the frame's stages (`SceneChange::update`). So the world is never replaced while a window is being drawn, which would free textures that the frame has drawn with.

**Who has the pointer and the keyboard** is then decided once for the frame, from what the last frame drew (`resolveInputOwnership`). The shortcuts, the gizmo, the picker and the engine all use that one answer. The first of these that applies has it: a grabbed cursor, a gizmo drag, the panels, the overlays, a handle of the gizmo, the game's blocking UI, the scene. No key answers while someone types into a field, while a popup is open, or while a gesture is held (`InputOwnership::midGesture`).

**No ImGui frame begins under the splash,** or under a loading screen that fills the window. It fills the window while the editor is hidden, and while shader programs compile, because ImGui's first frame builds a program, which would wait behind them.

**At the end of the frame,** the undo gesture is closed unless a mouse button is held or the same widget is still in use as in the frame before (`CommandStack::followWidget`).

**Every action is a row of one table** (`actions/editor_commands.h`). The row holds its key, when it can run (`canRun`) and what it does (`runCommand`). A key, a menu item (`commandItem`) and a button all run the row, so they follow one rule. The build fails when a command has no row, or when a key runs none.

## What the editor tells the engine

A program with an editor around the game tells the engine a few things. The editor writes them once a frame into `HostChrome` (`ctx.chrome`):

- the rectangle that the scene is drawn in, and what it shows there: a debug view, the grid;
- whether its panels have the pointer and the keys, and whether it has taken the view from a running game;
- whether the world is open to edits (`authoring`): the game does not run, or the editor is showing over it. Then nothing is kept from frame to frame for meshes that stand still ([visibility](../render/visibility.md));
- the entities that the Hierarchy's eye hides. While the world is open to edits, `HierarchySystem` adds them, and what is under them, to the frame's `HiddenSet` ([hiding](../ecs/hierarchy.md#hiding));
- the game's screens that nobody works on (`faintScreens`, `src/editor/overlays/faint_screens.h`), which the UI draws faint and lets a click through ([inside the UI](../ui/inside.md#the-frame));
- the effects that it previews;
- the keys, the buttons and the pointer that the game reads in place of the window's, while an AI agent plays it (`hands`);
- that it answers the window's close button itself.

The runtime writes none of these but the debug view that its `--view` names, and the defaults are right for a shipped game.

The editor's eye is the other thing it gives the engine. `CameraControllerSystem` publishes it as `ctx.hostView`, with the keys that fly it in an `InputMap` of its own.

## The look

The colors, the fonts and the shared sizes are constants of `ui/style/editor_style.h`, and every control is one function of `ui/`. A size that one panel alone needs is a named constant in that panel's file, so a change of the look is made in one place. A color that the loading screen shows too is the engine's (`LoadingPalette`), so the editor and the screen match.

There are two kinds of surface (`EditorStyle::Surface`): the frame behind the panels, and a panel. A docked panel is drawn as an island (`islandDockSpace`, `chrome/dock_islands.h`), from the rectangles that ImGui gives its dock nodes. ImGui does not publish those, so check the islands after an update of ImGui.

## The terminal

A program that draws its own questions and menus with letters, as Claude Code does, runs in a terminal inside the editor. Three parts make one:

- `Terminal` (core) starts the program and carries the bytes both ways. Its `update()` is called once a frame, shown or not. It reads for a bounded time and leaves the rest for the next frame, so a program that never stops writing holds no frame up.
- `TerminalScreen` (core) turns those bytes into letters in their places. It knows what programs write to an xterm, and leaves out the rest.
- `TerminalView` (UI) draws the letters, and passes on the keys and the mouse.

These hold for them:

- **What a program writes is untrusted.** No bytes, in whatever pieces they come, may end the editor, hold it up, or make its memory grow without end. So each number of a command is bounded, a command whose end does not come is given up, and only the newest lines are kept. `tests/editor/terminal.cpp` feeds the screen random bytes: a command that you add goes into its list too.
- **A program never learns what is in the clipboard.** It can put a text there, but only while the person has the keyboard in that terminal.
- **The program gets the keys while the terminal has the keyboard,** and the editor gets none, as with a text field. Three stay with the view: one that copies, one that pastes, and Ctrl+Tab, which goes on to the next window. Ctrl+Z goes out as the key that takes back typed text, because the real one would stop a program that no shell is behind. Ctrl or Alt with a sign or a digit reaches nobody. Only a key that moves or deletes goes on while it is held, so one Enter answers one question.
- **A line keeps its number** (`TerminalPlace`) while older ones go, so a selection stays on its text when new lines come.
- **The letters are those of the code face,** where JuliaMono stands behind Geist Mono and supplies the signs that programs draw. The face has no bold and no italics, so the view draws a bold letter twice, and leans an italic one.

## Rules that fail quietly

The compiler enforces none of these:

- **Every change that a core action makes to the world goes through a `Command`.** The UI cannot write around the history. The core can, and such a write works on the screen and breaks undo.
- **The label of a command outlives the command.** Use a literal or a static string, and never the `c_str()` of a temporary.
- **A menu item opens no modal.** A menu closes in the frame in which its item is clicked. So the item posts a request (`requests.h`), and a dialog outside the menu takes it.
- **A handle may outlive its asset.** Opening a scene drops what the next world does not use, and opening a project drops everything. So code that keeps a handle asks `tryGet` or `isAlive`.
- **A number, a checkbox, a color, an asset slot, a search and a tip use the editor's widgets** (`ui/widgets/fields.h`, `checkbox`, `colorField`, `pickAsset`, `searchField`, `itemTip`) and not ImGui's. Each keeps to the field's range and looks like the rest. A number widget takes its value and a `FieldSpec`, which holds its label, range, step and format.
- **A fixed size goes through `EditorStyle::px(units)`,** which scales design pixels by the display. Sizes and colors have names: `tests/editor/look.cpp` fails on a size or a color written as a number where it is used, in `px()`, `IM_COL32`, `ImVec4` or `faded()`.
- **Nothing changes the vertices of ImGui's draw lists.** They hold whatever ImGui added last, so the editor draws a shape that ImGui does not have itself.
- **A window with a title begins with `beginTitledWindow`,** a settings window with `beginSettingsWindow`, and a dialog with `beginDialog`. Its `dialogButtons` answer Escape and Enter. When two dialogs are asked for at once, the second opens as the first closes.

## Key files

- `src/editor/chrome/editor_system.h` - `EditorSystem`
- `src/editor/editor_state.h` - `EditorState` and its parts
- `src/editor/actions/editor_commands.h` - the table of commands
- `src/editor/input/input_ownership.h` - `InputOwnership`
- `src/editor/terminal/terminal.h` - `Terminal`
- `src/editor/ui/style/editor_style.h` - `EditorStyle`
