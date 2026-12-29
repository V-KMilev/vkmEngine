# Screens

How to show a score, how to make a button, a slider and a pause menu, and how to change to another level. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for. You can also draw a screen in the editor, under **Create > UI** ([UI in a game](../ui/using.md)), and only fill it from code.

## Show a score

```cpp
m_hud = UI::canvas(scene(), "HUD");
m_score = UI::text(scene(), m_hud, UIElement::at({0, 0}, {24, 24}, {400, 40}), "Score 0");
// when it changes:
setText(m_score, "Score " + std::to_string(score));
```

A `UI::Style` as the last argument sets the font, size, colors and a shadow. `UI::column` stacks lines.

## Make a button, a slider, a toggle or a choice

```cpp
EntityId play = UI::button(scene(), m_menu, UIElement::at({0.5f, 0.5f}, {0, 0}, {240, 52}), "PLAY");
onClick(play, [this] { startGame(); });

const UIElement place = UIElement::at({0.5f, 0}, {0, 80}, {240, 12});  // its top middle on the parent's, 80 down, 240 wide
EntityId speed = UI::slider(scene(), m_menu, place, 0.0f, 1.0f, m_speed);
onChange(speed, [this](float value) { m_speed = value; });
```

`onChange` gives 1 or 0 for a `UI::toggle`, and the number of the chosen one for a `UI::choice`.

## Make a pause menu

A canvas can hold the world while it shows, and open with an action. Set both in the editor, or here:

```cpp
UICanvas& menu    = get<UICanvas>(m_menu);
menu.pausesGame   = true;
menu.toggleAction = "Menu";
setHidden(m_menu, true);  // until the action opens it
onClick(resume, [this] { closeMenu(m_menu); });
onClick(settings, [this] { openMenu(m_settings); });
```

`openMenu` shows the settings in its place. Give them `pausesGame` too, and `closeMenu` or their `backAction` brings it back. An end screen has no action: show it when the round ends. Its button calls `restartScene()`.

## Put a label over something in the world

```cpp
const auto at = screen().toCanvas(worldPosition() + Math::WORLD_UP * 2.0f, get<UICanvas>(m_canvas));
setHidden(m_label, !at);  // nothing while the place is behind the camera
if (at) get<UIElement>(m_label).position = *at;
```

`toCanvas` measures from the top left of the canvas, so make the label with `UIElement::at({0, 0}, ...)`.

## Go to the next level, start again, or leave

`loadScene(nextLevel);` with a `std::string` field, `restartScene();` and `quit();`. While the next level loads, the old one plays on unseen, and the last call counts. So a death must not restart a level that is won.
