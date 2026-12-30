# The engine's architecture

These are the rules that all of the engine's code keeps: what may use what, where new code goes, what happens when something fails, and how the code is written. Read this page before you change the engine. A game's own code needs none of it.

What a frame does, and what every system is handed, is [The frame, step by step](frame.md). Each part of the engine has a page that names its folders ([the parts](../README.md)). How to build and test is [Building](../tools/building.md).

## What everything else stands on

These are used everywhere, so a mistake in one of them shows up far away:

- **`Scene` and its components.** A component is a plain struct, and none is registered ([Entities and components](../ecs.md)).
- **`FrameContext`**, which hands every system the services and what the systems before it made ([FrameContext](frame.md#framecontext)).
- **The two things an authoring program, such as the editor, tells the frame.** `HostView` (`ctx.hostView`) is a view to draw through instead of the scene's camera, and only `VisibilitySystem` reads it. `HostChrome` (`ctx.chrome`) says which input the program's own windows take, and what it wants the frame to show. A system asks what it must not take, and never which program it runs in. When the editor needs something new from the engine, it becomes a field of one of these two.
- **`NetSession`.** There is always one, also offline. `NetSession::simulates` says whether this computer moves an entity. Offline the answer is always yes, so a game for one player does not notice the session ([Inside networking](../net/inside.md)).
- **`Handle<T>`, `AssetRef<T>` and `ResourceManager`.** Each asset is owned once, code refers to it by a handle, and files save its name.
- **The formats of scenes, prefabs, projects and cooked assets.** Each file says its version, and each format has its own rule for a version it does not know ([What each format's version gate does](../io/inside.md#what-each-formats-version-gate-does)).
- **`RenderBackend`**, the seam between the engine and the graphics card for the frame. There is one more such seam, `EditorRenderHooks` (`system/render/editor_render_hooks.h`), for what only the editor draws. The half of the backend behind it is linked by the editor alone. New graphics work for the editor extends this second seam, and does not make a third.
- **`WindowSurface`** (vkmPlatform's `window/window_surface.h`), what a backend asks of the window. A program opens its window with `openWindow` (`app/host_window.h`) and names its backend in `app/backend_choice.h`.

`EditorSystem` (`editor/chrome/editor_system.h`) is the one system that holds other systems. It runs last and drives the engine from outside. If any other system seems to need another one, what it really needs is a product in `FrameContext` that nobody has defined yet.

## What must stay true

Do not trade one of these away for something else. If a change seems to need that, the design has a problem, so take it to the owner:

- **Engine code never names a graphics API.** It reaches the graphics card through `RenderBackend`, `EditorRenderHooks` and `WindowSurface`. Only a backend's own places (`src/backend/<api>/`, `shaders/<api>/`, `tests/**/<api>/`) and `app/backend_choice.h` name one. The docs suite checks this.
- **Engine code names no API of the operating system or the window.** It gets the Windows headers and GLFW through vkmPlatform, and Winsock through vkmNetwork. The docs suite checks this.
- **`Scene` is never edited to support a component.** `scene.add<T>` is all there is.
- **Components, behaviors, materials and terrains hold an `AssetRef<T>`**, never a pointer to an asset or a copy of one. A file stores names.
- **Systems never call each other,** but for `EditorSystem`. They pass things on through `FrameContext`.
- **A saved or cooked format never learns to read an old version.** There is no migration and no second reader. A change of a format goes to the owner first.
- **The engine runs on Windows and Linux only.** The docs suite checks that the docs say so.
- **The libraries follow the engine's switches** for asserts and for profiling ([Build definitions](../tools/building.md#build-definitions)).
- **There is no temporal antialiasing**, and nothing that needs a temporal filter.
- **A change of shape takes its users along.** When a type, a name or a format changes, the same change ports everything that uses it: the code, the scenes, the prefabs and the files beside the art. No alias and no second spelling stays behind.

## Where code lives

The engine's code is under one include root, `src/engine/`, in layers. The OpenGL backend is in `src/backend/opengl/`, the editor in `src/editor/`, the asset pipeline in `src/pipeline/`, the image decoders in `src/image/` and the programs in `app/`. The page of each part names its folders, and [the docs' first page](../README.md) lists the parts. A game's own code lives in its project, as that of `examples/` does, and never in the engine.

### The layer order

A folder includes only its own layer and those below. The engine, bottom to top:

```
base < input < resource < ecs < debug < io < net < core (the frame contract) < core/frame < core (its services) < system
```

- `core/` is two layers: its contract (`system.h`, `frame_context.h`, `clock`, `frame_job.h`, `frame_work`, `host_chrome`, `graphics`, `player_settings`, `input_map`, `cursor_asks.h`, `render_mode.h`, `project_boot`) is what every system includes; its services (`services`) stand above `core/frame/`, as some of them are that folder's.
- Inside `system/` the order is `physics < animation, camera, particle, ui, weather < audio < script, loading`: sound, particles, a following camera and the question what the weather does at a place cast through physics, a footstep is heard at an animation's marker and asks that question, the loading screen writes with the UI's text, and the behavior API offers games all of them, an animation's markers among them. Every other folder of `system/` is a peer.
- `system/render/` builds into `vkm_render`, which a gameplay module does not link, so no other folder includes it.
- Two seams cross the order by link, not include, as only the script system can read a behavior: the Script row's save and load (`system/script/scene_script.cpp`) and `ScriptComponent`'s constructors (`system/script/behaviors.cpp`).

The backend: `convention < asset < storage < frame < {offline, pass} < (top level)`; the top level's three shared files (`gl_profiler`, `gl_screen_triangle`, `gl_forward_programs`) are anyone's to include. The editor's core, `vkm_editor_core`, is its root and `actions, agent, chat, input, session, terminal, undo, view`, and links no ImGui; its UI, `vkm_editor`, is `ui, preview < overlays < asset_editors < panels < chrome`, a folder of one step a peer of the others there. No folder of the editor includes one that includes it back, its root aside. Above the engine: `src/image` < `src/pipeline` and `src/backend` < `src/editor` < `app/`. An include against this last order does not compile, and the docs suite fails on one against any of the others.

### Where new code goes

| If the code is... | It belongs in... |
|---|---|
| Per-frame work over the scene | `src/engine/system/<name>/` |
| An event a system posts | beside that system; `src/engine/core/frame/` when a peer reads it |
| Data on an entity | `src/engine/ecs/component/<subject>/` |
| A new asset kind | `src/engine/resource/asset/`, a row of `VKM_ASSET_KINDS` |
| Saving and loading | `src/engine/io/` |
| What goes on the wire | `src/engine/net/` |
| GPU work | `src/backend/opengl/`; a shader in `shaders/opengl/` |
| Editor UI or interaction | `src/editor/` |
| Reading source art | `src/pipeline/` |
| A log line, the window, threads, sound, sockets, physics, OpenGL objects | the library's own repository under `modules/` |
| Gameplay | a project's `src/`, never the engine |
| A test | `tests/<area>/<topic>.cpp`, named for the folder it tests |

The root of a folder holds its entry point and what its parts share. A feature gets a folder of its own only when the folder above needs it. Nothing is named `common`, `misc`, `utils` or `helpers`.

Find the closest sibling of what you add, and match it. A new thing that cannot take its siblings' shape usually means that the pattern was misread. The [recipes](../recipes.md) go through adding a component, a system, a render pass, a job, an asset kind, a setting or a test.

## When something fails

| What went wrong | What the code does |
|---|---|
| A programmer broke a precondition | `VKM_ASSERT(condition, "message")` |
| The same, at a public door or before a step that destroys something | `if (!VKM_GUARD(condition, "message")) return;` |
| Startup or loading cannot go on | `throw std::runtime_error(...)` |
| A lookup finds nothing | It returns `nullptr` or `false` |
| A handle is not valid | It is the null handle (index 0) |

- **The condition of `VKM_ASSERT` has no side effects**, as a build without asserts does not run it. `VKM_GUARD` is the same assert, and where asserts are off it logs an error and lets the code turn back.
- **Exceptions are for startup, loading and recovering on purpose**, never for code that runs in every frame.
- **What is read from outside the program is checked against its limits before it is trusted.** A reader refuses what it cannot represent. Only a number for which any value in the range will do, such as a project's tick rate, is brought into the range instead, with a warning.
- **An enum that indexes a table ends in `Count`, and a `static_assert` compares the two.** Better still, one list makes both the enum and the table, as `VKM_ASSET_KINDS` does.

A failure is told in up to three places, by who can do something about it:

- **`LOG_ERROR`** reaches the developer. Every failure is logged.
- **`reportError`** (`debug/error/engine_error_log.h`) is for what the author of the project caused, such as a behavior that throws or an asset that cannot be found. Any thread may call it. It logs the error and shows it in the session's list of errors, which the editor's Console has too.
- **A toast** tells the author that something they just did in the editor failed.

## Conventions

- **Axes**: [forward is -Z, right is +X and up is +Y](../getting-started.md#the-one-convention-that-will-catch-you), right-handed, as in glm.
- **Includes** name a file by its path in its module (`"ecs/scene.h"`), never by the file alone, and a library's file by the library's folder (`"vkm_log/logger.h"`). The include roots are `src/engine/`, `src/backend/opengl/` (the files in its root by name alone), `src/pipeline/`, `src/image/` (by name alone), `src/editor/` (its own files and the engine's), `app/` and `tests/`.
- **A header names a JSON value through `<nlohmann/json_fwd.hpp>`.** The whole of `<nlohmann/json.hpp>` costs every file that includes it, whether the file uses JSON or not, so only a header whose own code needs the whole type includes it, as `io/json/`'s helpers do. The docs suite holds the list and checks it.
- **Namespaces**: the engine, the backend, the editor and the pipeline are in `Vkm::Engine::`, the programs in `Vkm::App::` and the tests in `Vkm::Test::`. Each library has its own: `Vkm::Log::`, `Vkm::Platform::`, `Vkm::Audio::`, `Vkm::Network::`, `Vkm::Physics::`, `Vkm::OpenGL::`. A `.cpp` outside `Vkm` says `using namespace Vkm::Engine;` after its includes. No header says `using namespace`. None under `src/`, `app/` or `tests/` gives a namespace an alias, and a game's header does so only inside its own namespace ([Where your types live](../script/using.md#where-your-types-live)). The docs suite checks the rules about headers.
- **Do not name again what glm or the standard library names**: `glm::pi<float>()`, not a `PI` of your own.
- **A type that is reflected closes its namespace first**, as `VKM_REFLECT_BEGIN` opens its own:

```cpp
} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Transform)
    VKM_F(position)
    VKM_F(rotation)
    VKM_F(scale)
VKM_REFLECT_END()
```

- **Every log line has a category.** A `.cpp` says `#define VKM_LOG_CATEGORY "RENDER"` above its own header. The category names a subsystem, not a file. A file that does not log has none.
- **A gameplay behavior writes no Rule of 5.** Its reflected fields are bare public members, as a field's name is also its key in the file and its label in the inspector (`templates/default/src/game.h`).
