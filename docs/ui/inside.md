# Inside the UI

This page is for anyone who changes how the engine draws a game's UI. It covers the order of things in a frame, the loading screen and who decides when it goes, the one list of shapes that reaches the graphics card, and fonts. Read [The UI in a game](using.md) first.

## The frame

1. **A menu holds the world.** Before the clock begins the frame, the Engine asks whether a menu shows (`pauseForMenus`, `topMenu`). So a world opened behind a main menu runs no tick, and a menu opened in the last frame holds this one.
2. **A menu opens or closes.** `CanvasToggleSystem` runs in the Input stage. While a menu shows, it asks only the menu on top (`topMenu`): its `toggleAction` or `backAction` closes it, and `closeMenu` shows again the menu that `openMenu` hid for it (`UICanvas::openedOver`). While none shows, a canvas's `toggleAction` adds or removes its own `Hidden`, and every canvas forgets what it was opened over. This happens before the frame gathers what is hidden (`HiddenSet`), so a menu opens in the frame of the press.
3. **The pointer is settled.** `UISystem` runs in the Transform stage, after the gameplay. It first judges the pointer against what the *last* frame laid out, because that is what the player saw when they pointed. The lines of the hints then show the words of the element under the pointer (`showHints`). Then the text field with the focus takes the frame's typing (`TextFields`), so keys typed in the frame of the click that gave the focus go into the field.
4. **The canvases are laid out,** one after another. Below the topmost canvas that pauses the game, only those that pause too are ([menus](using.md#menus-that-pause-the-game)). Of each canvas the system lists the elements that show, each parent before its children. It goes through that list and never by recursion, so a UI may be nested to any depth (`UISystem::layOutCanvas`):
   - **It is listed.** Each element first shows the player's choice that its `UISetting` or `UIKeyBinding` names, and the reads of its `UIStats` as the last whole second closed them, written into its own text, which allocates nothing once it is long enough (`showSettings`, `StatsWindow`). So its size and its parts follow this frame's value. One with a `UIStats` is left out, with all below it, while the player hides stats.
   - **It gets its size,** each parent before its children: first every width, and then every height, as a wrapped text is as high as its width makes it. Where an element [fits its content](using.md#layout), the list is first gone through from its end, so each element is measured once, after all that is in it, however deep it lies. A canvas on which nothing fits skips that.
   - **It is placed and drawn,** with the clip and the opacity of its parent.
   - **It is closed,** from the end of the list again: a scroll view measures what its children drew.

Input is read at the start of a frame, before the UI is laid out. So the panels that block the pointer are those of the last layout (`InputMap::setPointerBlockers`).

`UIDrawWriter` turns shapes and text into the draw list. The canvases, the loading screen's steps and the frame-rate readout all use it. The readout is a debug view (`DebugCategory::FrameRate`), so a shipped game never shows it.

**A text field holds the keyboard** through the input (`InputMap::setTextFocused`): while a field has the focus, a key belongs to the UI, as a click on a panel does, so no action reads it. The input learns it at the end of the UI's frame: the keys held down then are let go, and the repeats of the last one type nothing. The focus is held once, in the scene (`TextFocus`), so two fields never have it.

**In the editor**, three facts of `HostChrome` count:

- While the editor holds the pointer (`HostChrome::capturePointer`), nothing is hovered, pressed or scrolled. The UI still finds what is under the pointer (`UIDrawData::pointerTarget`), so that the editor can pick it.
- The canvases that nobody works on (`HostChrome::faintScreens`) are laid out first, so under the others, and drawn faint. `pointerTarget` leaves them out, so a click goes through them to the scene. What is under the pointer on one of them is `UIDrawData::faintTarget`, for the editor's double click.
- While the editor shows another view in place of the running game's (`HostChrome::viewTaken`), no canvas is laid out.

## The loading screen

The loading screen is there so that a player can tell a game that loads from one that hangs. In every frame it shows, something moves: a sheen crosses the bar of the step at work, on the engine's screen and on a game's picture alike. Each step names its work and shows how far through it is, as a bar and in hundredths (`Arrival::share`). A step is one or more stages ([Arrival](../render/arrival.md)), which count alike however much each has to do, as how much the later ones have is known only once they open. So the bar never goes back, and is full only when the step is done. A world that has not arrived yet is at the step it will begin at. The words are data (`stageWords`), so the editor's notices and the bench say the same.

**Who decides.** `SceneChange` alone knows where a world is on its way in (`Arrival`): asked for, in place and waiting for the renderer, or ready. It also says whether the world is covered (`SceneChange::covered`).

- `LoadingSystem` draws what the arrival says. It tells `SceneChange` whether the screen hides the whole frame (`LoadingFrame::covers`), and the backend reads the same. So a frame is covered for every reader or for none.
- In a host that draws no loading screen, the world counts as covered from the moment it is asked for.
- The input, `isCovered()`, the bench and the editor all ask `SceneChange`.
- A world built in code is covered like one that was loaded (`SceneChange::coverUntilReady`).
- The splash at the start (`SplashSystem`) covers the world too, until its last entry begins to fade out (`SplashFrame::ending`). It is a system and not a scene, so it goes on while the world is replaced or paused. A world that is ready under it is drawn from that fade on, and no sooner, so what the world's first frames make does not show.
- A world played alone stands still while it is covered for the first time ([The fixed step](../core/frame.md#the-fixed-step)).

**What it waits for.** A load replaces the world only after the screen has covered a few frames (`SceneChange::COVERED_FRAMES`). The player therefore sees the screen before a long frame.

**What runs under it.** The screen moves only in frames that are drawn, so the work in each frame must stay short. Work ahead of need ends at a share of the display's refresh after the frame began, `FrameWork::COVER_SHARE` ([work ahead of need](../core/work-ahead-of-need.md)).

**How it is drawn.** `LoadingSystem` lays the screen out in the frame's viewport: a game's window, or the editor's view, so the editor draws no screen of its own. It writes a backdrop (`LoadingFrame::backdrop`: the shade, the glow, and the picture it fills or fits) and a draw list (`ctx.cover`) of the steps and the names. Its sizes are its own, and its colors are `LoadingPalette`'s, which the editor's look takes too. One pass (`GLLoadingPass`) draws the backdrop in one draw over the viewport, then the list through `GLUIPass`. While the world is covered, the UI takes the pointer.

**Its picture.** The screen holds one picture, the one it shows. `LoadingSystem` names it (`LoadingBackdrop::picture`) when the project opens and in the first frame of each cover: the arriving scene's (`SceneChange::arrivingScene`, `LoadingScreen::pictureFor`), or the engine's mark. A world built in code, or a scene outside the project, shows the game's `picture` and no scene name. A name that is new, or whose file was written since, makes `GLLoadingPass` let go of the old picture and read the new one on a worker (`GLNamedImage`, which holds the splash's images too). The picture goes up in pieces before the renderer's other work ahead of need (`Render/Images`), so a large one costs the cover no late frame, and a cold start has it while its programs still compile. Until it is up, the backend says so (`RenderReadiness::loadingPending`) and the screen's content stays out: the shade alone shows, never another scene's picture. A picture that is up only as the screen fades out does not start to come in.

## The draw seam

`UIDrawData` (`core/frame/ui_draw_data.h`) is all that passes from the engine's UI to the backend. It is one stream of quads and a list of commands, each with a clip rectangle and the font atlas or picture it reads. Text, plain shapes and pictures therefore share draw calls. `GLUIPass` draws each command with alpha blending, without the depth test, cut to its clip.

## Fonts

A font file is an asset kind of its own. The cook bakes it once, at one height (`FONT_BAKE_PIXELS`), into a picture that stores the distance to the edge of each letter. Its smaller copies (mips) serve small text. The hosts load it cooked ([loading an asset](../io/inside.md#loading-an-asset)).

**The characters** are the rows of `FontAsset::RANGES`, each a run named for its script or mark, so a script is added in one place, and its capitals in `Utf8::capitals`. Each takes a glyph, in the order of the rows, whether the file has it or not. One the file lacks has no advance and no picture, so it draws nothing and takes no room. A change of the rows is a change of the cooked font, so it needs a new `COOKER_VERSION` ([the cook](../pipeline/inside.md)).

**The bake** reads the font with stb_truetype, but draws each glyph's outline itself. stb_truetype multiplies the points of a composite glyph's scaled part by the scale twice, so the bake places each part of a composite by its own transform. It cuts the curves into straight edges, as close as half a step of the stored distance, and measures each texel's distance to the nearest edge. An edge further away than the distance field reaches is skipped, as the value there is clamped.

**The atlas** has a power of two on each side, so each level of its mips keeps whole texels. It is as wide as it is tall or twice as wide, whichever is the smallest that the glyphs fit, so it wastes at most half of itself.

When a host with a window opens a project, it loads the engine's font (`ENGINE_UI_FONT`) and the project's (`Project::fonts`) with `loadFonts`. `ResourceManager::swap` leaves fonts in place, so they stay when another scene loads.

## Key files

[UI](../ui.md#where-the-code-is) names the folders and the systems. Beside them:

- `src/engine/system/ui/ui_draw_writer.h` - `UIDrawWriter`
- `src/engine/system/ui/ui_text_fields.h` - `TextFields`, and `ui_settings.h` beside it - `showSettings`
- `src/engine/system/ui/ui_fonts.h` - `loadFonts`; `ENGINE_UI_FONT` is in `src/engine/io/asset/engine_assets.h`
- `src/engine/system/loading/loading_palette.h` - `LoadingPalette`
- `src/pipeline/cook/font/font_bake.h` - `bakeFont`, `FONT_BAKE_PIXELS`
- `src/backend/opengl/pass/overlay/gl_ui_pass.h` - `GLUIPass`, and `gl_loading_pass.h` beside it - `GLLoadingPass`
- `src/backend/opengl/asset/gl_named_image.h` - `GLNamedImage`, an image read by name for the splash and the loading screen
