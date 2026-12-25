# Add a character

This recipe brings a person from a model file into the game: one who stands on the ground, walks and runs with the right animation, and has the camera behind them. You need a model with a skeleton, and clips for standing, walking and running. They can be in one file or in a file each.

Light the Town has the finished thing. `vkm new town -t light_the_town` copies it, and the code below is its walker's.

## In the editor

1. **Make the body.** Choose **Create > Character**. It has a capsule that collides, a body that does not fall over, and a `CharacterController`. The cylinder you see only shows how large it is.
2. **Bring in the model.** Drop the file on the window. It is placed in the scene, with an `Animator` in it. A file that holds only clips is added to the rig that is loaded, so bring in the model with the skin first.
3. **Put it into the body.** In the Hierarchy, drag the model onto the character. Set its position to zero, so that its feet stand on the ground, and delete the cylinder, which is called `Body`. Turn the model until it faces -Z, the engine's forward.
4. **Name the clips.** Find the `Animator`, which is on the model or just below it, and add three **Speed Clips**, from slow to fast: standing from 0, walking from about 0.1, running from about 3 meters a second. Give the walk and the run the speed they were made at as their **Natural Speed**, and each plays faster or slower to match, so the feet do not slide.
5. **Make the camera follow.** Select the camera, add a **Follow Camera**, and set its **Target** to the character. Name a **Look Action**, such as `Look`: the player turns the camera while holding its button. Without one, the camera turns only while your code [hides the cursor](../input.md#on-the-frame).
6. **List the keys** in **File > Settings...**, on the Input page: `Move/Forward`, `Move/Right`, `Run`, `Jump` and your Look Action. S on `Move/Forward` and A on `Move/Right` push below zero: click the key, and pick **Pushes Below Zero**.

## In the code

7. **Make it walk.** Add a behavior to the character. In the tick it says where to go, and the controller does the rest. `controller` is the entity's `CharacterController`, and the two speeds are fields in meters a second:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    facing                = alongView(axis("Move/Right"), axis("Move/Forward"));
    m_sprinting           = Math::hasDirection(facing) && held("Run");
    controller->moveInput = facing * (m_sprinting ? sprintSpeed : jogSpeed);
    if (pressed("Jump")) controller->jumpRequested = true;
```

8. **Turn it to where it goes,** a little in each tick, and only while it goes somewhere:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    if (Math::hasDirection(facing)) {
        Transform& body = get<Transform>();
        body.rotation = glm::slerp(body.rotation, Math::lookRotation(facing), Math::damp(turnSpeed, dt));
    }
```

9. **Choose the clip by its speed,** with `playBySpeed(controller->measuredSpeed);`.
10. **Save it as a prefab,** so that other levels can use it.

## Next

- A step, a slope, crouching or a ladder: [the character controller](../physics/using.md#the-character-controller).
- Footsteps on every ground: [Hear a footstep](sound-and-animation.md#hear-a-footstep). **Create > Character** has given it its **Footsteps** already.
- Clips for crouching, a sword in the hand, a head that looks around: [Animation in a game](../animation/using.md).
- A fall as a ragdoll: [Ragdolls](../physics/using.md#ragdolls).
