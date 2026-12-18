# The UI in a game

This page is for anyone who builds a game's menus and readouts. It says how to place elements on the screen, how text, buttons and sliders work, and how a menu pauses the game. It also covers who gets the pointer, how to point at the world, and how to make a text field.

## The component model

A `UICanvas` is the root of one layer of UI. Of several canvases, the one with the higher `sortOrder` is drawn on top and gets the pointer first. Below it are entities with a `UIElement`, which is for the screen what `Transform` is for the world. To it you add what the element is: a `UIImage`, a `UIText`, a `UIButton`, a `UIScroll`, a `UIStack`, or a control on a button.

**When nothing shows,** check these:

- The `UIElement` is below the entity with the `UICanvas`, not on it.
- Every entity between the two has a `UIElement` too.
- The `UIImage`, the `UIText` or the `UIButton` is on an entity with a `UIElement`.

**Opacity.** An element's `opacity` multiplies the alpha of everything below it, so a whole panel fades by one number. At 0 the element and what is below it are skipped, as if hidden.

**Hiding.** A canvas or an element under `Hidden` is not laid out at all ([hiding](../ecs/hierarchy.md#hiding)). Its `UIElement::screenRect` is then empty.

The [reference](../reference/components.md#ui) gives every field.

## Layout

**Where an element hangs.** `anchor` picks a point of the parent and `pivot` a point of the element, both from 0 to 1 from the top left. The pivot is placed on the anchor, and `position` moves it from there.

**Units.** `position` and `size` are in the canvas's reference pixels. They are scaled by the height of the view over the canvas's `referenceHeight`, so an element keeps its corner and its proportions on any screen.

**Size from the parent.** `relativeSize` adds a share of the parent's size to `size`. So `(1, 1)` with a `size` of zero covers the whole parent, and with a negative `size` it leaves a margin. A size below zero counts as zero.

**Rows and columns.** A `UIStack` places its children one after another, in a column or a row. A hidden child takes no room, so the rest close up. The stack itself keeps its size.

## Menus that pause the game

A pause menu is a canvas with two fields set. It needs no code but a Resume button that hides it.

- **`pausesGame`** holds the world still and frees the cursor while the canvas shows.
- **`toggleAction`** names an action that shows and hides the canvas. The menu opens in the frame in which the key is pressed.

Save the canvas with a `Hidden` on it, so the game starts without it. Leave the `Hidden` away for a main menu over the first level: the world then stands still from its first frame, and the behaviors under the canvas still start, so they can answer its buttons.

Neither field does anything while the editor holds the world, by its Pause or because the scene is only open. In a network game the world belongs to the server, so `pausesGame` does not stop it.

**A menu that pauses hides the canvases under it.** They draw nothing and take no pointer, unless they pause as well. So you never hide the game's readouts by hand. A canvas with a higher `sortOrder` still draws.

Light the Town's main menu, pause menu and end screen are in `examples/light_the_town/src/menus.cpp`.

## Clipping and scrolling

`UIElement::clipChildren` cuts off what is below an element at its edges, for drawing and for the pointer. It does not cut the element's own text, so put text that must stay in a box under a parent that clips.

`UIScroll` moves its children by `offset` and always clips them. It measures its own content, and keeps `offset` within `range()` in every frame, so a very large number means "the bottom".

The wheel scrolls the innermost scroll view under the pointer. Over a panel, `input().wheel()` is zero, so scrolling a list never does something in the game as well.

## Text

`UIText::text` is UTF-8. One font serves a wide range of sizes. It covers printable ASCII, Latin-1 and the marks in `FontAsset::MARKS`. Any other character draws nothing.

- **Lines.** A newline always starts a new line. With `UIText::wrap` on, a line too wide for the element breaks at the last space that fits, or inside a word that is wider than the element.
- **Placing.** `align` and `valign` place the lines in the element. Text that is too tall goes past its edge.
- **Measuring.** `measureText` (`system/ui/text_layout.h`) gives the width that is drawn.
- **A button's label** is a centered `UIText` on the button's own entity.

### Fonts

A font is a `.ttf` or `.otf` file of the project, listed under `fonts` in `project.json`. A `UIText` names its font by that file, or names none for the engine's own. A name that no font has draws nothing. Fonts belong to the project and not to a scene, so they stay when another scene loads.

## Interaction

**Who gets the pointer.** The topmost element that blocks the pointer gets it. A `UIImage` or a `UIButton` blocks while `UIElement::blocksPointer` is on, and text never does. So a panel takes the click from a button behind it. Turn `blocksPointer` off for something meant to be clicked through, such as a crosshair.

**Clicks.** When a button is pressed and released with the pointer over it, the engine sends a `UIClickEvent` (`core/frame/ui_events.h`). A behavior hears it through `onClick`.

**A click on a menu never fires a weapon.** A press that begins over a panel belongs to the UI. Until it is released, every action reads that button as up, so gameplay code never has to ask. For anything else, such as hiding a crosshair, ask `input().pointerOverUI()`.

**Looking around with the mouse turns the pointer off.** With `CursorMode::Disabled`, nothing is hovered or pressed.

### Sliders, toggles and choices

A `UISlider` or a `UIToggle` sits on a `UIButton`. A `UIChoice` names two buttons, its back and next arrows. How they look is up to the project: their parts, such as a slider's fill and knob, are images and text. Each frame, the engine places the parts by the value. Make a slider's and a toggle's parts children of the button, with `blocksPointer` off.

When the pointer changes a value, the engine sends a `UIValueEvent`, heard through `onChange`. A value that the game writes is shown and sends none.

### The engine's controls

These functions (`ecs/ui_build.h`) each build a finished control with one call: `UI::canvas`, `UI::panel`, `UI::text`, `UI::column`, `UI::row`, `UI::button`, `UI::slider`, `UI::toggle` and `UI::choice`. A `UI::Style` gives the look: font, colors, rounding, and a shadow that keeps text readable over the scene. [Screens](../recipes/screens.md) has them in use.

## The world on the screen

`ScreenView` (`core/frame/screen_view.h`) goes between the screen and the world. `rayThrough` turns a point of the window into a ray into the world, as exact far from the world's origin as at it. `toCanvas` turns a point of the world into a place on a canvas, for a name over a head. A behavior gets a `ScreenView` from `screen()`, and the ray under the cursor from `pointerRay()`. Both use the part of the window that shows the scene, which in the editor is not all of it.

## Text input

There is no component for a text field. You build one from these pieces:

- `input().text()` gives the characters typed in this frame.
- `input().typed(key)` says whether an editing key was pressed or repeated.
- `Utf8::append` and `Utf8::previous` (`base/utf8.h`) edit UTF-8 by whole characters.
- `measureText` says where the caret goes: how wide the text before it is.

A field is a `UIButton`, whose click gives it the focus, with a left-aligned `UIText` on it, a thin `UIImage` for the caret, and a behavior that edits the text while it has the focus:

```cpp
for (char32_t c : input().text()) {
    std::string typed;
    Utf8::append(typed, c);
    text.text.insert(m_at, typed);
    m_at += typed.size();
}
if (input().typed(Key::Backspace) && m_at > 0) {
    const size_t from = Utf8::previous(text.text, m_at);
    text.text.erase(from, m_at - from);
    m_at = from;
}
```

The typed keys still reach the game's own actions. So use a field where the game is not listening, such as a menu or a pause screen.

## The loading screen

While a world is on its way in, the engine's loading screen covers it, and fades once the world is ready. This happens for a load, a restart and a server's next scene. The world already runs under it, and a behavior asks `isCovered()` whether the player can see it yet.

The screen waits for what the world has from its scene file and its first tick: its assets, its terrain, its light and its bakes. It does not wait for what the game loads, spawns or changes later. So load in `onStart` what must be there when the screen lifts. A game that changes something in every frame does not keep the screen up.

A project does not change the loading screen. It adds to the splash at startup: list your logos under `splash` in `project.json`, and they show after the engine's own.

## Not built

A stack that grows to fit its children or spreads them, 9-slice sprites, parts of a larger picture, a scrollbar, controls beyond the slider, the toggle and the choice, moving the focus with the keyboard, animation of the UI, UI in the world (place a label each frame with `ScreenView::toCanvas`), and a visual mode for editing in 2D.
