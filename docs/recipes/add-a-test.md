# Add a test

Every change to the engine comes with a test that would fail without it. This recipe writes one: where it goes, what it may use, and how you know that it tests anything. It takes a few minutes, as a new test needs no change to the build.

The example is the test of the camera that follows a player: `tests/camera/follow.cpp`.

**1. Say the promise.** The name of a test is a promise that a user would understand. It says what works, and not which function is called:

<!-- snippet: ../../tests/camera/follow.cpp -->
```cpp
TEST("a follow camera stands behind its target, a wall between them pulls it in short of the wall, and once clear it eases back out") {
    Game game;
```

It goes to `tests/<area>/<topic>.cpp`. The area is the folder of the code that it is about, and becomes the test's label.

**2. Choose the smallest stage that can show it:**

| To test | Use | From |
|---|---|---|
| One system | `World`: a scene, a clock, an input, and no engine | `tests/harness/world.h` |
| A whole game, or a server alone | `Game`: an engine without a window, whose clock the test drives. `Shows::Nothing` makes it a server | `tests/harness/game.h` |
| A file that is read or written | the scratch folder that each test gets | `tests/harness/scratch.h` |
| A server with its clients | both ends in one process | `tests/harness/lockstep.h` |
| What the editor does | its commands, without a window | `tests/editor/desk.h` |
| The picture | the renderer, off the screen | `tests/render/opengl/gpu.h` |

Use the engine as a game, the editor or a user does. A test that reaches into a class's insides breaks when the class is improved.

**3. Write what must hold.** `CHECK` notes a failure and goes on. `REQUIRE` stops the test, for what the rest depends on. `CHECK_NEAR` compares with a tolerance:

<!-- snippet: ../../tests/camera/follow.cpp -->
```cpp
    CHECK_NEAR(at.back(), glm::vec3(0.0f, HEIGHT, DISTANCE), 0.01f);
```

Work out the expected number, and say in a comment where it comes from. Do not copy it from what the code printed, and do not make the tolerance wider until the test passes.

Test the edges too: none, one, the largest, and the value that turns the feature off.

**4. Watch it fail.** Run it by name, with the change and then without it:

```bash
./build/bin/vkm_engine_tests "camera: a follow camera stands behind its target, a wall between them pulls it in short of the wall, and once clear it eases back out"
```

A test that passes without your change tests something else. Break the code on purpose, see the test fail, and put the code back.

[Testing and measuring](../tools/testing.md) has the rest: how to run one area, how pictures are compared, and what needs a graphics card.
