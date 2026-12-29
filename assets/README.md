# The files that the engine brings

**For a project.** The editor copies one into the project, to the same path, the first time it is used there.

| Folder | What is in it |
|---|---|
| `effects/` | The campfire, the torch, the smoke and the explosion of **Create**, with what they draw and play |
| `grading/` | The color table that changes nothing, which **Bring In Neutral** in Render Settings copies |
| `materials/` | The white default, still water, and the sea |
| `meshes/` | The shapes of **Create**, and the surface of a still pool |
| `scenes/` | What a new scene begins as |

**For the engine and the editor.** They read these where they are, and no project gets a copy.

| Folder | What is in it |
|---|---|
| `engine/` | The checker that stands where a picture is missing, and a table for the light on shiny things |
| `engine/editor/` | The clay, the bone and the studio of the previews, and the agents that the AI Chat offers |
| `engine/fonts/` | The editor's letters and icons, and the font of a game's text that names none |
| `engine/logo/` | The logo of the splash, the menu bar's mark, and the icon of a window. `tools/logo/` draws the first two |
| `engine/stand_ins/` | Two cubes and six materials that are drawn once behind the loading screen, so that a new kind of thing does not halt the game |
| `engine/weather/` | The sounds of rain, wind, thunder, and steps in snow |

`src/engine/io/asset/engine_assets.h` and `src/editor/engine_defaults.h` name each file. How a project gets its copy is in [The engine's own files](../docs/pipeline/importing.md#the-engines-own-files).
