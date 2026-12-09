# Add a render setting

A render setting is a choice about the picture that a project makes and a player may change, such as the shadows' size or how strongly the colors are graded. This recipe takes one from the project's file to the shader that uses it. Other settings of a project, such as its gravity or its name, work the same way but live in a different struct.

The example is the strength of the color grading, `RenderSettings::gradingStrength`.

**1. Add the field.** In `src/engine/io/project/render_settings.h`, give the struct a field, and its default to what an old project should get:

<!-- snippet: ../../src/engine/io/project/render_settings.h -->
```cpp
    float       gradingStrength = 1.0f;
```

Then give it a row in the reflect block below, with its limits and the tip that the editor shows:

<!-- snippet: ../../src/engine/io/project/render_settings.h -->
```cpp
    VKM_F(gradingStrength, 0.0f, 1.0f, "How much of the graded color replaces the frame's")
```

Now `project.json` saves it, under the field's name. That name is part of the format.

**2. Refuse what cannot be drawn.** The limits of the row hold only the slider, and somebody can write any value into the file by hand. When one would break the picture, add a check to `RenderSettings::revertUnrenderable`, which every setting passes through. A plain strength needs none: its pass clamps it (step 4).

**3. Show it in the editor.** In `src/editor/panels/render_settings_panel.cpp`, one line draws it:

<!-- snippet: ../../src/editor/panels/render_settings_panel.cpp -->
```cpp
    rows.slider<&RenderSettings::gradingStrength>("%.2f");
```

**4. Use it.** A pass reads it from the view, `view.settings`, and hands it to the shader:

<!-- snippet: ../../src/backend/opengl/pass/post/gl_composite_pass.cpp -->
```cpp
    display.gradingStrength = graded ? std::clamp(view.settings->gradingStrength, 0.0f, 1.0f) : 0.0f;
```

At the value that means "off", the pass should skip the work and not only its result.

**5. Look at two places that are easy to forget:**

- **The quality tiers** (`src/engine/core/graphics.cpp`). When the setting costs time or memory, each tier sets it. A whole effect also goes into `limitEffectsTo`, so that one that the project has off stays off.
- **The first draws** (`GLStandIns::shapeOf` in `src/backend/opengl/frame/gl_stand_ins.cpp`). Behind the loading screen the engine draws each kind of thing once, so that the driver is ready for it. A setting that changes no shader and no target is listed there, so that moving its slider does not start those draws again.

**6. Check.** Three things are left:

- **Write a test of the picture** with the setting on and off ([Tests of the picture](../tools/testing.md#tests-of-the-picture)). `tests/render/opengl/display.cpp` has the one for this setting.
- **Make the list of settings again:** `python3 tests/docs/reference.py`.
- **Say it on a page** when a game maker should know it ([Rendering in a game](../render/using.md#render-settings)).

A setting of another kind starts in another header: `src/engine/io/project/project.h` holds the project's own, and `src/engine/ecs/settings/` a scene's. [The list of settings](../reference/settings.md) names the file of each.
