# Add a component to the engine

A component is a plain struct that says one thing about an entity, such as its color or its weight. This recipe adds one to the engine: the struct, its place in the scene file, and its card in the editor. Follow it when several games could use the data. What only your game needs [stays in its own code](../script/using.md#where-a-value-lives).

The example is `Outline`, which draws a line around a mesh.

**1. Write the struct.** It goes to `src/engine/ecs/component/<subject>/`, in a header of its own that includes `base/reflect/reflect.h`, and stands in the namespace `Vkm::Engine`:

<!-- snippet: ../../src/engine/ecs/component/render/outline.h -->
```cpp
struct Outline {
    glm::vec3 color{1.0f, 0.55f, 0.1f};
    float     width        = 2.0f;
    bool      throughWalls = false;
    bool      enabled      = true;
};
```

Give each field the default that a new one should have. The struct's comment says what it does, and its first sentence goes into the list of components. The struct holds data only: a system does the work.

**2. List the fields to save.** Below the namespace, in the same header, the reflect block names each field that a person sets. The two numbers are the limits of a slider, and the text is the tip that the editor shows:

<!-- snippet: ../../src/engine/ecs/component/render/outline.h -->
```cpp
VKM_REFLECT_BEGIN(::Vkm::Engine::Outline)
    VKM_F(color, "Shown as the tonemap shows it, however bright the scene")
    VKM_F(width, 0.0f, 8.0f, "Pixels of the window")
    VKM_F(throughWalls, "Drawn where something stands in front of the mesh too")
    VKM_F(enabled, "Off costs nothing")
VKM_REFLECT_END()
```

**A field without a row is not saved.** It is gone when the scene is loaded again, without a message. Leave out only what the engine works out in each frame.

**3. Give it a name in the scene file.** Add a row to `VKM_SCENE_VALUE_COMPONENTS` in `src/engine/io/scene/scene_components.h`: `X(Outline, "Outline")`. The text is the key in every saved scene, so never change it later. Include its header in `scene_component_types.h` beside it, and add `VKM_COMPONENT_ROW(Outline)` to the file of its folder in `src/engine/io/scene/rows/`, or the build stops at the link. Saving, loading, undo, prefabs and the **Add Component** menu follow from the row.

**4. Draw its card.** The row needs two functions and `VKM_COMPONENT_CARD(Outline)`, or the build stops at the link. All three go to the `cards_*.cpp` of the subject, in `src/editor/panels/inspector/`. `cardInfo` gives the card's title, its place in the menu, a hint and an icon. `drawCard` draws one line for each field:

<!-- snippet: ../../src/editor/panels/inspector/cards_render.cpp -->
```cpp
    c.row<&Outline::color>();
    c.slider<&Outline::width>("%.1f px");
```

**5. Use it, and check.** Four things are left:

- **Read it in a system**, with `scene.forEach<Outline>(...)` ([Add a system](add-a-system.md)).
- **Write a test** of what it does ([Add a test](add-a-test.md)). One test already saves and loads every component of the list, so yours too.
- **Make the list of components again:** `python3 tests/docs/reference.py`.
- **To send it to other players** is one more step, and the game decides it ([What replicates](../net/using.md#what-replicates)).
