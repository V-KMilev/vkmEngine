# Add a render pass

A pass is one step of drawing the frame, such as the shadows, the fog or the bloom. The renderer runs its passes in one fixed order, and each reads what the ones before it made. Use this recipe for an effect that none of them can take. How a surface looks is usually changed in a shader that exists.

The example is the pass that draws the line around outlined meshes, `src/backend/opengl/pass/scene/gl_outline_pass.cpp`.

**1. Decide what it reads.** A pass never looks at the scene. `RenderView` (`src/engine/system/render/render_view.h`) holds what a frame is drawn from, and the engine fills it without knowing the graphics API. When your effect needs something new from the world, add it there first, as `buildOutlines` does for outlines. When it is switched by a setting, [add the setting](add-a-setting.md).

**2. Write the pass.** It derives from `GLPass` and goes to `light/`, `scene/`, `post/` or `overlay/` in `src/backend/opengl/pass/`. Its `execute` first asks whether there is anything to draw:

<!-- snippet: ../../src/backend/opengl/pass/scene/gl_outline_pass.cpp -->
```cpp
void GLOutlinePass::execute(GLFrameContext& ctx) {
    const RenderView& view = ctx.view;
    if (view.lists.outlines.empty()) return;
```

A pass that is off must cost nothing. These rules hold for the rest of it:

- **Set what you use.** The backend puts back the default state before each pass, all but the viewport, the scissor and the bindings.
- **Make no OpenGL call of your own.** Objects and state go through vkmOpenGL (`vkm_opengl/core/context.h`), which skips a set that changes nothing. What it lacks is added there, with a test.
- **Draw meshes through a `GLDrawList`,** as one draw for many meshes, and never mesh by mesh.
- **Send what changes each frame through `ctx.stream`.**
- **Ask `src/backend/opengl/convention/gl_depth.h` about depth,** and in a shader `shaders/opengl/include/depth.glsl`. Never write `1.0` or `GL_LESS`.
- **Open no profiler zone for the whole pass.** The loop opens one.

**3. Write the shader.** Its folder is `shaders/opengl/<group>/<name>/`, with one file for each stage, such as `vertex.shader` and `fragment.shader`. The pass names the folder when it makes the program:

<!-- snippet: ../../src/backend/opengl/pass/scene/gl_outline_pass.cpp -->
```cpp
    : m_shader("scene/outline")
```

[Shaders](../tools/building.md#shaders) has the file names and the code that shaders share.

**4. Give it its place.** In `src/backend/opengl/gl_backend.h`, add a member to `GLBackend` and raise its `PASS_COUNT`, or the list does not compile. Then add a row to the list in its constructor, after the passes whose results it reads.

<!-- snippet: ../../src/backend/opengl/gl_backend.cpp -->
```cpp
        {"Outline",      m_outlinePass},
```

What a later pass reads of yours goes on `GLFrameContext`, as a pointer that is null until your pass sets it.

**5. Check.** Three things are left:

- **Add the row to the table of passes** in [Inside the renderer](../render/inside.md#the-passes). The docs suite compares it with the list.
- **Write a test of the picture** in `tests/render/opengl/` ([Tests of the picture](../tools/testing.md#tests-of-the-picture)): a small scene where the effect must show, and the same one where it must not.
- **Measure it** in a scene with a lot to draw ([Measuring a change](../tools/testing.md#measuring-a-change)).
