# The UI in a game

This page is for anyone who builds a game's menus and readouts. It says how to place elements on the screen, how text, buttons and sliders work, and how a menu pauses the game. It also covers who gets the pointer, how to point at the world, and how to make a text field.

## The component model

A `UICanvas` is the root of one layer of UI. Of several canvases, the one with the higher `sortOrder` is drawn on top and gets the pointer first. Below it are entities with a `UIElement`, which is for the screen what `Transform` is for the world. To it you add what the element is: a `UIImage`, a `UIText`, a `UIButton`, a `UIScroll`, a `UIStack`, or a control on a button.

**When nothing shows,** check these:

- The `UIElement` is below the entity with the `UICanvas`, not on it.
- Every entity between the two has a `UIElement` too.
- The `UIImage`, the `UIText` or the `UIButton` is on an entity with a `UIElement`.

**Opacity.** An element's `opacity` multiplies the alpha of everything below it, so a whole panel fades by one number. At 0 the element and what is below it are skipped, as if hidden.

**Colors.** The numbers of a UI color are what the display shows, so 0.5 is a middle gray. The colors of the world, such as a material's, a light's or an outline's, are linear, and the same numbers look lighter there. To show one of them in the UI, such as a team's color beside its score, convert it with `glm::convertLinearToSRGB` (`glm/gtc/color_space.hpp`).

**Hiding.** A canvas or an element under `Hidden` is not laid out at all ([hiding](../ecs/hierarchy.md#hiding)). Its `UIElement::screenRect` is then empty.

The [reference](../reference/components.md#ui) gives every field.

## Layout

**Where an element hangs.** `anchor` picks a point of the parent and `pivot` a point of the element, both from 0 to 1 from the top left. The pivot is placed on the anchor, and `position` moves it from there.

**Units.** `position` and `size` are in the canvas's reference pixels. They are scaled by the height of the view over the canvas's `referenceHeight`, so an element keeps its corner and its proportions on any screen. At a `referenceHeight` of 0 the canvas is not scaled: one of its pixels is one of the screen's.

**A narrow screen.** By its height alone, a canvas on a 4:3 screen shows less of its width than on a 16:9 one, so a wide menu loses its edges. Give such a canvas a `referenceWidth`, the width that all of it needs. In a view too narrow for that width, the canvas is scaled by the width and nothing is cut. In a wider view the height decides, as before.

**Size from the parent.** `relativeSize` adds a share of the parent's size to `size`. So `(1, 1)` with a `size` of zero covers the whole parent, and with a negative `size` it leaves a margin. A size below zero counts as zero.

**Size from the content.** With `fit`, an element takes its width, its height or both from what is in it: its words or its children, whichever need more room. `size` is then the margin around them, so a centered label with a `size` of `(32, 16)` has 16 pixels on its left and its right, and 8 above and below. A changed word shows in its new size at once. Held by an `anchor` and a `pivot` of 1, the element grows to the left.

- A text that wraps and fits its height is as high as its lines, which break at the width that the element has.
- A child counts with its size alone. Its `position` adds nothing, and neither does its `relativeSize`, which is a share of the size that comes out.
- An empty text is as large as its `size` alone, and a picture always keeps the size you gave it.

**Rows and columns.** A `UIStack` places its children one after another, in a column or a row. A hidden child takes no room, so the rest close up. The stack keeps its own size, unless it fits its children: then it is as long as all of them, with the `spacing` between. So a line in two colors is a row that fits, of texts that fit. A stack begins at its own edge, so for a frame around a row, put the row into an element that fits it.

## Menus that pause the game

A pause menu is a canvas with two fields set. It needs no code but a Resume button that hides it.

- **`pausesGame`** holds the world still and frees the cursor while the canvas shows. Such a canvas is a *menu*.
- **`toggleAction`** names an action that opens the canvas over the game and closes it again. The menu opens in the frame in which the key is pressed.

**Only the menu on top hears the keys.** While a menu shows, the one drawn last closes on its `toggleAction` or its `backAction`, and no other canvas opens or closes. So the pause menu never opens over a main menu, nor closes under the settings.

**A menu opened over another goes back to it.** `openMenu(settings)` hides the menu on top and shows the settings in its place. `closeMenu(settings)`, or a press of the settings' `backAction`, hides them and shows that menu again. Give each such menu a `backAction` bound to Escape, and Escape steps back one menu at a time, from the pause menu back to the game. A canvas that does not pause goes back the same way, by `closeMenu` alone, as it hears no `backAction`. When no menu shows, a hidden canvas forgets what it was opened over.

Save the canvas with a `Hidden` on it, so the game starts without it. Leave the `Hidden` away for a main menu over the first level: the world then stands still from its first frame, and the behaviors under the canvas still start, so they can answer its buttons.

Neither field does anything while the editor holds the world, by its Pause or because the scene is only open. In a network game the world belongs to the server, so `pausesGame` does not stop it. The player's character gets no keys there while the menu shows: each tick's command has every action up.

**Write a menu's words while it shows.** The engine shows some menus without a call of the game's: a main menu at the world's start or on a Back, a pause menu on its `toggleAction`. Write such a menu in `onRealtimeUpdate` while it is not hidden: that runs after the Menu action and before the canvas is laid out, so the menu never shows a frame of old words. Write one that only the game opens where it calls `openMenu`.

**A menu that pauses hides the canvases under it.** They draw nothing and take no pointer, unless they pause as well. So you never hide the game's readouts by hand. A canvas with a higher `sortOrder` still draws. Write the readouts under a main menu in `onRealtimeUpdate` too: `onUpdate` does not run behind the menu, so the first frame of play would show the words they were saved with.

Light the Town's main menu, pause menu and end screen are in `examples/light_the_town/src/menus.cpp`.

## Clipping and scrolling

`UIElement::clipChildren` cuts off what is below an element at its edges, for drawing and for the pointer. It does not cut the element's own text, so put text that must stay in a box under a parent that clips.

`UIScroll` moves its children by `offset` and always clips them. It measures its own content, and keeps `offset` within `range()` in every frame, so a very large number means "the bottom".

The wheel scrolls the innermost scroll view under the pointer. Over a panel, `input().wheel()` is zero, so scrolling a list never does something in the game as well.

## Text

`UIText::text` is UTF-8. One font serves a wide range of sizes. It covers the letters of Europe's national Latin alphabets and of Vietnamese, and the marks of their text: dashes, curly quotes, the bullet, the ellipsis and the euro sign (`FontAsset::RANGES`). Any other character, and one that the font file lacks, draws nothing.

- **Lines.** A newline always starts a new line. In the Inspector, Enter types one. With `UIText::wrap` on, a line too wide for the element breaks at the last space that fits, or inside a word that is wider than the element.
- **Placing.** `align` and `valign` place the lines in the element. Text that is too tall goes past its edge.
- **Capitals.** With `UIText::capitals` on, every letter draws as its capital, whatever the text holds, so a screen written in capitals shows the engine's words that way too: a key's name, an enum's name, a readout. The sharp s draws as SS. Measuring, wrapping and a text field's caret go by the capitals.
- **Measuring.** `measureText` (`system/ui/text_layout.h`) gives the width that is drawn.
- **A button's label** is a centered `UIText` on the button's own entity.
- **Writing it from a behavior.** `setText(part, words)` writes a text's words, and changes nothing when they are the same, so a HUD may write every frame. `findPart(root, name)` finds a part of a part, such as a row's value:

```cpp
setText(findPart(findPart("Best"), "Value"), std::to_string(m_best));
```

### Fonts

A font is a `.ttf` or `.otf` file of the project, listed under `fonts` in `project.json`. The editor adds each font that you import to the list, and the Fonts page of Project Settings shows it. A `UIText` names its font by that file, or names none for the engine's own. A name that the list does not have draws nothing, and the log says so once. Fonts belong to the project and not to a scene, so they stay when another scene loads.

## Interaction

**Who gets the pointer.** The topmost element that blocks the pointer gets it. A `UIImage` or a `UIButton` blocks while `UIElement::blocksPointer` is on, and text never does. So a panel takes the click from a button behind it. Turn `blocksPointer` off for something meant to be clicked through, such as a crosshair.

**Clicks.** When a button is pressed and released with the pointer over it, the engine sends a `UIClickEvent` (`core/frame/ui_events.h`). A behavior hears it through `onClick`. Every control is a button underneath, so one listener that plays a flat sound (`playFlatSound`) gives every click of a menu its sound.

**A click on a menu never fires a weapon.** A press that begins over a panel belongs to the UI. Until it is released, every action reads that button as up, so gameplay code never has to ask. For anything else, such as hiding a crosshair, ask `input().pointerOverUI()`.

**Looking around with the mouse turns the pointer off.** With `CursorMode::Disabled`, nothing is hovered or pressed.

**Hints.** A `UIHint` on an element names a `UIText`, its `line`, that shows the hint's words while the pointer is over the element or anything below it, such as the line at the foot of a settings screen that says what the row under the pointer does. While the pointer is over no element whose hint names that line, the line is empty, so the engine alone writes it. The pointer is over what blocks it, so give a row that a hint describes a `UIImage`, a clear one if it should not show.

### Sliders, toggles and choices

A `UISlider` or a `UIToggle` sits on a `UIButton`. A `UIChoice` names two buttons, its back and next arrows, which stop at the first option and at the last. How they look is up to the project: their parts, such as a slider's fill and knob, are images and text. Each frame, the engine places the parts by the value. Make a slider's and a toggle's parts children of the button, with `blocksPointer` off.

When the pointer changes a value, the engine sends a `UIValueEvent`, heard through `onChange`. A value that the game writes is shown and sends none.

### Tabs

A `UITab` on a button names its `page`, an element. A click on the tab shows the page and hides the pages of the tabs beside it, those under the same parent, so a settings screen's tabs need no code. The tab whose page shows is the chosen one, and rests in its `onColor`. Save the screen with every page but one `Hidden`; the screen opens again on the page the player chose last.

### Settings

A `UISetting` on a slider, a toggle or a choice ties it to one of the choices that the engine keeps for the player, so a settings screen needs no code. In every frame the control shows the choice, and a change by the player sets it before `onChange` hears it. A slider stays where the player drags it, and shows the choice once it is let go. The runtime keeps the choices in the player's `settings.json` ([the program](../app.md)), so they hold the next time. It writes the file as a press ends, so once for the drag of a slider, and as the game closes. The editor drops them when you press Stop.

| Choice | The control's value |
|---|---|
| `Volume` | 0 silent to 1 full: the master volume, or the volume under it of the bus that its `name` names |
| `MouseSensitivity` | a multiplier on how fast the game's own look turns, above 0 |
| `InvertY` | 1 turns the view down as the mouse moves up; off until the player chooses |
| `FieldOfView` | the vertical field of view in degrees, which a camera with `takesPlayerFov` draws at; the active camera's own until the player chooses |
| `Quality` | the tier, by `GraphicsPreset`'s order from 0, and none while the settings match no tier |
| `Shadows` | the shadows' resolution, by its place in `RenderSettings::SHADOW_RESOLUTIONS` from 0 |
| `SoftShadows` | 1 filters the shadows of what moves under a sun with a size, 0 compares once |
| `AntiAliasing` | the MSAA samples, by their place in `RenderSettings::MSAA_SAMPLE_COUNTS` from 0, where 0 is none |
| `TextureFiltering` | the anisotropic samples, 1 or more |
| `AmbientOcclusion` | 1 on, 0 off |
| `Reflections` | 1 on, 0 off: the screen-space reflections |
| `Bloom` | 1 on, 0 off |
| `RenderScale` | the scene's resolution in percent of the view's, from 50 to 100 |
| `Fullscreen` | 0 in a window, 1 fullscreen, 2 borderless ([what they are](../render/using.md)). A toggle, or a choice of two options, offers the first two |
| `VSync` | 1 on, 0 off. On, no picture tears, and what the player does shows about two refreshes later; a player who wants a shorter latency turns it off ([from input to picture](../core/frame.md#from-input-to-picture)) |
| `FrameCap` | frames a second at most, 0 for none; none until the player chooses. The loading screen is not held to it |
| `ShowStats` | 1 shows each `UIStats`, 0 hides them; off until the player chooses |
| `Game` | the game's own choice that its `name` names, such as a crosshair: the project's value until the player picks one |

A game lists its own choices under `choices` in `project.json`, each with its value until the player picks one; Project Settings has a Game Choices page for them. A `Game` setting shows and sets one like any other: a slider's value, a toggle's 1 or 0 or a choice's index is the value. A behavior reads it with `choice("Crosshair")`, which gives the player's pick, else the project's value. A name the project does not list reads 0, is never set, and warns once.

A behavior reads all of the player's settings with `playerSettings()`, and changes them by giving back a copy, `setPlayerSettings(chosen)` (`PlayerSettings`, `src/engine/core/player_settings.h`). What the game sets and the player never changed is empty there, so it follows the game's next version. A Defaults button calls `setPlayerSettings({})`: from the next frame on, the game and its window are as a new player finds them. `input().resetBindings()` does the same for the keys.

The graphics options are the settings a tier sets ([the player's choices](../render/using.md)): they change the frame from the next one, are kept like the tier, and an effect that the project has off stays off. Once one differs from every tier, `Quality` shows the option after the tiers if the choice has one, such as `"CUSTOM"`, and none otherwise.

Give a slider the range the choice should have. A toggle is on at 1. A choice's index is the value, except for the quantities, `Volume`, `MouseSensitivity`, `FieldOfView`, `TextureFiltering`, `RenderScale` and `FrameCap`: their options are read as numbers, and the one nearest the choice is shown. An option that is no number, such as `"Custom"`, is never chosen, but `FrameCap` reads one as no cap. A number may be followed by its unit. `Volume` goes from 0 to 1 here too, so half is `"0.5"` and not `"50%"`. So `{"60", "75", "90"}` offers three fields of view, `{"60", "144", "NONE"}` three frame caps, and `{"Off", "On"}` is a `VSync` choice.

A quantity's `readout` names a `UIText` that shows its value as a number in its unit: `Volume` and `RenderScale` as a percent, `MouseSensitivity` as a multiplier with two decimals, `FieldOfView` in whole degrees, `TextureFiltering` as a multiplier, and `FrameCap` in frames a second, or a dash for no cap. Make it the slider's child, at its right, so the player can read the value and set it again later. The engine writes it only when the number changes. The other choices show themselves, so they need none.

A `UIStats` on a `UIText` shows how the game runs, each read as its label and its value. `reads` lists them in the order shown, joined by two spaces, or one on each line with `stacked`; the default, `FrameRate` and `Ping`, shows `FPS 144  PING 32 MS`. The text changes once a second, and a read that nothing measured is left out. Each read is what the last whole second held, except the lows, which are of the last 1000 frames. The 1% low is the frame rate of the slowest 1% of them on average, ten frames, and the 0.1% low is that of the slowest one. Before 1000 frames have passed, a low is of at least the slowest frame so far. The frames behind the loading screen count in no low, and the lows start again after it. `vkm bench` counts its lows the same way (`core/frame/frame_lows.h`). A thousand frames are the fewest of which 0.1% is a whole frame, so a hitch stays in the 0.1% low for as long as it is among the last 1000 frames: 33 seconds at 30 FPS, 7 at 144. A time shows a tenth under ten and wholes from ten on.

| Read | Shows | Left out |
|---|---|---|
| `FrameRate` | the frames of the second: `FPS 144` | until a second has passed |
| `Low1` | the 1% low, the hitches that a mean hides: `1% LOW 98 FPS` | until a second has passed, and behind the loading screen |
| `Low01` | the 0.1% low, the slowest of the last 1000 frames: `0.1% LOW 61 FPS` | until a second has passed, and behind the loading screen |
| `FrameTime` | the mean frame: `FRAME 6.9 MS` | until a second has passed |
| `Cpu` | the mean time the frame thread worked before its present: `CPU 4.2 MS` | where nothing measured the frame thread |
| `Gpu` | the mean time the GPU took for a frame: `GPU 5.1 MS` | where nothing timed the GPU |
| `Latency` | the mean time from reading a frame's input to showing its picture, with every wait in it, also vsync's: `LATENCY 17 MS`. What the mouse, the desktop (in a window) and the display itself add is not in it | where nothing tells when a picture is shown, and with vsync until the GPU had a second with time to spare ([from input to picture](../core/frame.md#from-input-to-picture)) |
| `Ping` | the round trip to the server: `PING 32 MS` | on a server, offline, and until a client has timed one |
| `Loss` | the share of the server's packets that a client missed: `LOSS 2.0%` | on a server, offline, and in a second the server sent nothing |

It and everything below it show only while the player chooses `ShowStats`. Put it in a corner of the HUD, and the choice on the settings screen.

The player's sensitivity and inverted look apply to a camera with a `FollowCamera`, and their field of view to a camera with `takesPlayerFov` ([Cameras](../render/using.md#cameras)). A game's own look reads `mouseSensitivity` and `invertY` of `playerSettings()` itself.

### Key buttons

A `UIKeyBinding` on a button with a `UIText` shows the key of an action, by the name of its first binding. A click waits for the next key or mouse button, which then becomes the action's. Escape gives up, and so do a click elsewhere, which goes where it lands, and hiding the button. A key that another action holds changes places: that action takes the key given up, and both buttons show it at once. An action left with no key shows a dash. While it waits, the text shows the `prompt`, and the press goes to the button alone: it reaches no action, and a click does not press the button again. `scale` picks the binding: -1 shows and replaces the key that pushes an axis below zero, such as A on `Move/Right`. A behavior does the same with `input().rebindOnNextPress(action)` ([Rebinding](../input.md#rebinding)).

### The engine's controls

These functions (`ecs/ui_build.h`) each build a finished control with one call: `UI::canvas`, `UI::panel`, `UI::text`, `UI::column`, `UI::row`, `UI::button`, `UI::slider`, `UI::toggle`, `UI::choice` and `UI::textField`. A `UI::Style` gives the look: font, colors, rounding, and a shadow that keeps text readable over the scene. [Screens](../recipes/screens.md) has them in use.

## The world on the screen

`ScreenView` (`core/frame/screen_view.h`) goes between the screen and the world. `rayThrough` turns a point of the window into a ray into the world, as exact far from the world's origin as at it. `toCanvas` turns a point of the world into a place on a canvas, for a name over a head. A behavior gets a `ScreenView` from `screen()`, and the ray under the cursor from `pointerRay()`. Both use the part of the window that shows the scene, which in the editor is not all of it.

## Text fields

A `UITextField` makes a button a field that the player types into. `UI::textField` builds one: a button with a left-aligned `UIText` and a thin caret. A click gives it the focus and stands the caret at the nearest letter. Escape, a click elsewhere or hiding the field takes the focus away. While it has the focus:

- **Typing edits the text** at the caret: characters go in, and Backspace, Delete, Left, Right, Home and End work as in any field. The caret blinks, and stays lit while the player types.
- **The keyboard reaches no action**, so a field may sit where the game listens, such as a chat line over the world. A key held down as the field takes the focus is let go, and types nothing until it is pressed again.
- **Enter sends a `UISubmitEvent`** with the text:

```cpp
onSubmit(m_chat, [this](const std::string& line) { m_lines.push_back(line); });
```

The text is the `UIText`'s, on one line, and the game reads or writes it there. A line wider than the field is cut at its sides: it shows its start, and scrolls to the caret while the field has the focus. `maxLength` caps how many characters the player can type.

`focusField(field)` gives a field the focus, and takes it from the field that had it; with a null entity it only takes the focus away. The player types into the field from the next frame, so the key that opened a chat line is not in it. `scene().state<TextFocus>().field` (`ecs/component/ui/ui_text_field.h`) says which field has the focus.

For a field of another kind, the pieces are there: `input().text()` gives the characters typed in this frame, `input().typed(key)` says whether an editing key was pressed or repeated, `Utf8::append` and `Utf8::previous` (`base/utf8.h`) edit UTF-8 by whole characters, and `measureText` says how wide the text before a caret is, in capitals or not.

## The loading screen

While a world is on its way in, the engine's loading screen covers it, and fades once the world is ready. This happens for a load, a restart and a server's next scene. A world played alone starts under it, and then stands still until it begins to fade ([Time and pause](../script/using.md#time-and-pause)). A server's runs on there, and a behavior asks `isCovered()` whether the player can see it yet.

The screen waits for what the world has from its scene file and its first tick: its assets, those of each prefab that a behavior's field names, its terrain, its light and its bakes. It does not wait for what the game loads, spawns or changes later. So load in `onStart` what else must be there when the screen lifts. A game that changes something in every frame does not keep the screen up.

The engine's own screen shows the engine's mark, the game's name and the scene's, and three steps, each with a bar and its words, and the one at work with how far through it is. A game gives its own on the Loading Screen page of Project Settings, which writes `loading` in `project.json`:

```json
"loading": {
    "picture": "loading/square.jpg",
    "scenes": [
        {"scene": "scenes/harbor.json", "picture": "loading/harbor.jpg"}
    ]
}
```

A scene listed under `scenes` shows its own picture, any other scene the `picture`, and with neither the engine's own screen shows. Both paths are from the project's root. The picture fills the screen, cut evenly at its sides or at its top and bottom, and the steps run along its foot over a shade. It carries no mark and no names, so a picture shows what the game wants seen. The cook packs the pictures as it packs images. The engine keeps one in memory, the one shown last, and reads another when its scene is asked for: the screen begins as its dark shade, and the picture fades in once it is read. So a restart shows its picture at once, and a short load may show the shade alone. A picture that is not among the project's assets is named in the log, and the engine's own screen shows in its place.

The splash at startup is the game's too: list your logos under `splash` in `project.json`, and they show after the engine's own.

## Not built

A stack that spreads its children over its length, 9-slice sprites, parts of a larger picture, a scrollbar, controls beyond the slider, the toggle, the choice, the tab, the key button and the text field, selecting, copying and pasting text in a field, a field of several lines, moving the focus with the keyboard, animation of the UI, UI in the world (place a label each frame with `ScreenView::toCanvas`), a flat view to lay a canvas out in (the elements are dragged in [the scene's view](../editor/using.md#the-view)), a loading screen laid out as a canvas, and tips on the loading screen.
