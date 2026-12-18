# Screens

How to show a score, how to make a button, a slider and a pause menu, and how to change to another level. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

You can also draw a screen in the editor, under **Create > UI** ([UI in a game](../ui/using.md)), and only fill it from code.

## Show a score

```cpp
m_hud = UI::canvas(scene(), "HUD");
m_score = UI::text(scene(), m_hud, UIElement::at({0, 0}, {24, 24}, {400, 40}), "Score 0");
// when it changes:
scene().get<UIText>(m_score).text = "Score " + std::to_string(score);
```

A `UI::Style` as the last argument sets the font, the size, the colors and a shadow. `UI::column` stacks several lines.

## Make a button, a slider, a toggle or a choice

```cpp
EntityId play = UI::button(scene(), m_menu, UIElement::at({0.5f, 0.5f}, {0, 0}, {240, 52}), "PLAY");
onClick(play, [this] { startGame(); });

const UIElement place = UIElement::at({0.5f, 0}, {0, 80}, {240, 12});
EntityId volume = UI::slider(scene(), m_menu, place, 0.0f, 1.0f, sound().volume());
onChange(volume, [this](float value) { sound().setVolume(value); });
```

`onChange` gives 1 or 0 for a `UI::toggle`, and the number of the chosen one for a `UI::choice`.

## Make a pause menu

A canvas can hold the world while it shows, and open with an action. Set both in the editor, or here:

```cpp
UICanvas& menu    = scene().get<UICanvas>(m_menu);
menu.pausesGame   = true;
menu.toggleAction = "Menu";
onClick(resume, [this] { setHidden(scene(), m_menu, true); });
```

An end screen is the same without the action: show it when the round ends. Its button calls `restartScene()`.

## Put a label over something in the world

```cpp
const UICanvas& canvas = scene().get<UICanvas>(m_canvas);
if (auto at = screen().toCanvas(worldPosition() + Math::WORLD_UP * 2.0f, canvas))
    scene().get<UIElement>(m_label).position = *at;
```

`toCanvas` measures from the top left of the canvas, so make the label with `UIElement::at({0, 0}, ...)`. It gives nothing while the place is behind the camera.

## Go to the next level, start again, or leave

`loadScene(nextLevel);` with a `std::string` field, `restartScene();` and `quit();`. Each waits for the end of the frame.
