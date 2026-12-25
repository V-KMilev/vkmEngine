# Add a choice of the game's own

A choice that only your game has, such as the look of its crosshair, is kept like the engine's own settings. The player picks it on a settings screen, the engine keeps the pick for the next start, and a behavior reads it. Only the read is code, and [Recipes](../recipes.md#before-you-copy) says what the names in it stand for.

1. **List it.** In **File > Settings...**, add it on the Game Choices page with a name, such as `Crosshair`, and its value until the player picks one. It goes into `project.json`, under `choices`.
2. **Show it.** On the settings screen, add a `UISetting` with `Game` and that `name` to a slider, a toggle or a choice ([Settings](../ui/using.md#settings)). Its value is the slider's value, the toggle's 1 or 0, or the choice's index.
3. **Read it** in a behavior, where it is used:

```cpp
const auto style = static_cast<Crosshair>(std::lround(choice("Crosshair")));
```

`choice` gives the player's pick, else the project's value. A name that the project does not list reads 0 and warns once. The runtime keeps the picks in the player's `settings.json`, and one that does not read there gives the project's value. In the editor a pick lasts until Stop.
