# Inside the UI

This page is for anyone who changes how the engine draws a game's UI. It covers the order of things in a frame, the loading screen and who decides when it goes, the one list of shapes that reaches the graphics card, and fonts. Read [The UI in a game](using.md) first.

## The frame

1. **A menu opens.** `CanvasToggleSystem` runs in the Input stage. When a canvas's `toggleAction` is pressed, it adds or removes the canvas's own `Hidden`. This happens before the frame gathers what is hidden (`HiddenSet`), so a menu opens in the frame of the press.
2. **The pointer is settled.** `UISystem` runs in the Transform stage, after the gameplay. It first judges the pointer against what the *last* frame laid out, because that is what the player saw when they pointed.
3. **The canvases are laid out.** The system goes through the visible canvases once, each parent before its children, and passes the clip and the opacity down. It walks a canvas with a stack of the elements still open, not by recursion, so a UI may be nested to any depth; an element is closed, and a scroll view measures what its children drew, once its last child is laid out. Below the topmost canvas that pauses the game, it lays out only those that pause too ([menus](using.md#menus-that-pause-the-game)).

Input is read at the start of a frame, before the UI is laid out. So the panels that block the pointer are those of the last layout (`InputMap::setPointerBlockers`).

`UIDrawWriter` turns shapes and text into the draw list. The canvases, the loading screen's line and the frame-rate readout all use it. The readout is a debug view (`DebugCategory::FrameRate`), so a shipped game never shows it.

**In the editor**, two facts of `HostChrome` count. While the editor holds the pointer (`HostChrome::capturePointer`), nothing is hovered, pressed or scrolled. The UI still finds what is under the pointer (`UIDrawData::pointerTarget`), so that the editor can pick it. While the editor shows another view in place of the running game's (`HostChrome::viewTaken`), no canvas is laid out.

## The loading screen

The loading screen is there so that a player can tell a game that loads from one that hangs. In every frame it shows, something moves, and a line names the work under way and counts what it waits for. The count and the bar never go back. The words are data (`stageWords`), so a host that draws its own screen says the same.

**Who decides.** `SceneChange` alone knows where a world is on its way in (`Arrival`): asked for, in place and waiting for the renderer, or ready. It also says whether the world is covered (`SceneChange::covered`).

- `LoadingSystem` draws what the arrival says. It tells `SceneChange` whether the screen hides the whole frame (`LoadingFrame::covers`), and the backend reads the same. So a frame is covered for every reader or for none.
- In a host that draws no loading screen, the world counts as covered from the moment it is asked for.
- The input, `isCovered()`, the bench and the editor all ask `SceneChange`.
- A world built in code is covered like one that was loaded (`SceneChange::coverUntilReady`).
- The splash at the start (`SplashSystem`) covers the world too. It is a system and not a scene, so it goes on while the world is replaced or paused.

**What it waits for.** A load replaces the world only after the screen has covered a few frames (`SceneChange::COVERED_FRAMES`). The player therefore sees the screen before a long frame.

**What runs under it.** The screen moves only in frames that are drawn, so the work in each frame must stay short. Work ahead of need ends at a share of the display's refresh after the frame began, `FrameWork::COVER_SHARE` ([work ahead of need](../core/work-ahead-of-need.md)).

**How it is drawn.** One pass (`GLLoadingPass`) draws its three layers: the water, which is the backend's; a draw list of its own (`ctx.cover`), drawn through `GLUIPass`; and the bar, also the backend's. While the world is covered, the UI takes the pointer. A host that draws its own cover over its viewport, as the editor does (`HostChrome::drawsCover`), gets none of the engine's, but the same covering and the same pace.

## The draw seam

`UIDrawData` (`core/frame/ui_draw_data.h`) is all that passes from the engine's UI to the backend. It is one stream of quads and a list of commands, each with a clip rectangle and the font atlas or picture it reads. Text, plain shapes and pictures therefore share draw calls. `GLUIPass` draws each command with alpha blending, without the depth test, cut to its clip.

## Fonts

A font file is an asset kind of its own. The cook bakes it once, at one height (`FONT_BAKE_PIXELS`), into a picture that stores the distance to the edge of each letter. Its smaller copies (mips) serve small text. The hosts load it cooked ([loading an asset](../io/inside.md#loading-an-asset)).

When a host with a window opens a project, it loads the engine's font (`ENGINE_UI_FONT`) and the project's (`Project::fonts`) with `loadFonts`. `ResourceManager::swap` leaves fonts in place, so they stay when another scene loads.

## Key files

[UI](../ui.md#where-the-code-is) names the folders and the systems. Beside them:

- `src/engine/system/ui/ui_draw_writer.h` - `UIDrawWriter`
- `src/engine/system/ui/ui_fonts.h` - `loadFonts`; `ENGINE_UI_FONT` is in `src/engine/io/asset/engine_images.h`
- `src/pipeline/cook/font/font_bake.h` - `bakeFont`, `FONT_BAKE_PIXELS`
- `src/backend/opengl/pass/overlay/gl_ui_pass.h` - `GLUIPass`, and `gl_loading_pass.h` beside it - `GLLoadingPass`
