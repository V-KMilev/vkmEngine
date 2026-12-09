# Moving and acting

How to move a character, jump, aim, shoot, and make things appear and go. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Move a character, and jump

List the actions `Move/Forward`, `Move/Right` and `Jump` in `project.json` ([Listing actions](../input.md#listing-actions)). Then steer in the tick, where the camera looks. This is Light the Town's walker:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    const glm::vec3 move  = alongView(axis("Move/Right"), axis("Move/Forward")) * speed;
    controller->moveInput = move;
    if (pressed("Jump")) controller->jumpRequested = true;
```

`controller` is the entity's `CharacterController` ([Add a character](add-a-character.md)).

## Follow it with the camera

Add a `FollowCamera` to the camera, and set its `target` to the character. [Cameras](../render/using.md#cameras) has the rest.

## Aim at the cursor

```cpp
if (auto ray = pointerRay())
    if (auto hit = cast(ray->origin, ray->direction, 100.0f)) aimAt(hit->point);
```

## Shoot, or see whether something is in the way

`cast` finds the first thing that a line meets. It passes over the entity that asks, and a `QueryFilter` narrows it more:

```cpp
if (auto hit = cast(eye, forward, range)) damage(hit->entity);
```

## Make a prefab appear

Give the behavior a `PrefabRef` field, such as `impact`, and set it in the editor. The last argument is a parent, so that the new entity moves along with what was hit. Leave it out when nothing needs to move:

```cpp
instantiate(impact, Transform{hit->point}, hit->entity);
```

In a network game, `instantiateShared` makes it for every player. Only the server may call it.

## Do it later, or wait between two

`destroyAfter(lifetime);` removes the entity after that time. `after(2.0f, [this] { openGate(); });` calls your code later, unless the behavior is gone by then. A cooldown is a member that counts down in the tick:

```cpp
m_wait = std::max(0.0f, m_wait - dt);
if (m_wait > 0.0f || !pressed("Fire")) return;
fire();
m_wait = cooldown;
```
