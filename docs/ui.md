# UI

The UI is what a game draws flat on the screen: menus, buttons, a score, a health bar. You build it from entities, like everything else in a scene. This page also covers the two screens the engine shows by itself, the splash at startup and the loading screen. Read it before you make a menu, or before you change how any of these is drawn.

## The ideas

- **An element** is an entity with a `UIElement`, which says where on the screen it is and how large. Elements nest, and an element is placed inside its parent.
- **A canvas** is the root of a layer of elements. A game can have several, such as one for what the player always sees and one for the pause menu, and the higher one is drawn on top. A canvas that holds the game while it shows is a menu, and a menu opened over another goes back to it when it closes.
- **What an element shows** is a component of its own: a `UIImage` fills it with a color or a picture, a `UIText` writes in it, and a `UIButton` makes it take clicks.
- **An anchor** is the point of the parent that an element hangs from, such as a corner or the middle. So the element stays in its corner on any screen.
- **Reference pixels** are the unit of every size. You design for one screen height, and the engine scales the result to the real one.
- **A control** is a button with more to it: a slider, a switch, a choice between options, a text field, a tab or a key button. The engine builds a finished one for you with one line, but for the last two, which are a button with one component more.
- **A setting** ties a control to one of the choices that the engine keeps for the player, such as the volume or the field of view. So a settings screen needs no code.
- **The pointer belongs to the topmost element under it.** A click on a menu never reaches the game behind it.
- **The splash** shows the engine's mark when a game starts, and then the game's own logos.
- **The loading screen** covers the world while it loads, and fades when the world is ready. A game may show its own picture on it, one for each scene.

## How a frame goes

A key that opens a menu is seen first, so the menu shows in the frame in which the key was pressed. After the gameplay code has run, the UI looks at the pointer. It judges it against what the last frame showed, because that is what the player saw when they clicked. Then it goes through every canvas, places each element inside its parent, and writes down what to draw. The renderer draws that over the finished picture of the world.

## What it talks to

- **[script](script.md)** builds menus, changes their text, and hears the clicks and the new values.
- **[input](input.md)** gives the pointer and the wheel. The UI tells it where the pointer is taken, so a click on a panel fires no weapon.
- **[core](core.md)** knows whether the world is ready, which the loading screen shows, and holds the game's time while a menu pauses it.
- **[render](render.md)** draws the result, and the loading screen's backdrop and pictures.
- **[resource](resource.md)** holds the fonts and the pictures.

## Go deeper

| To | Read |
|---|---|
| Build a menu or a readout, place elements, use the controls, show text | [The UI in a game](ui/using.md) |
| Change how the UI is laid out and drawn, how fonts work, or the loading screen | [Inside the UI](ui/inside.md) |
| See every field of an element or a control | [Components](reference/components.md#ui) |
| Copy a score, a button, a pause menu or a settings page | [Screens](recipes/screens.md), [Saves and settings](recipes/saves-and-settings.md) |

## Where the code is

- `src/engine/system/ui/` holds the systems: `ui_system.h` lays the canvases out and settles the pointer, `canvas_toggle_system.h` opens menus on a key, and `text_layout.h` measures text.
- `src/engine/system/loading/` holds the loading screen, and `src/engine/system/splash/` the splash.
- `src/engine/ecs/component/ui/` holds the components, one header each, and `src/engine/ecs/ui_build.h` the functions that build finished controls.
- `src/engine/core/frame/arrival/scene_change.h` decides when a world is covered and when it is ready.
