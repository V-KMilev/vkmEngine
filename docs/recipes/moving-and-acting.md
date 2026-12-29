# Moving and acting

How to move a character, aim, shoot, and make things appear and go. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Move a character, and jump

List `Move/Forward`, `Move/Right`, `Run` and `Jump` in `project.json` ([Listing actions](../input.md#listing-actions)). Then steer the `CharacterController` in the tick, where the camera looks ([Add a character](add-a-character.md)), as Light the Town does:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    facing                = alongView(axis("Move/Right"), axis("Move/Forward"));
    m_sprinting           = Math::hasDirection(facing) && held("Run");
    controller->moveInput = facing * (m_sprinting ? sprintSpeed : jogSpeed);
    if (pressed("Jump")) controller->jumpRequested = true;
```

## Follow it with the camera

Give the camera a `FollowCamera` with the character as its `target`. [Cameras](../render/using.md#cameras) has the rest, first person too.

## Put it somewhere else

`teleport(to);` puts the entity at a place in the world at once, standing still, as at a respawn. Its player then looks the way `to` faces. [Teleporting](../physics/using.md#teleporting) says how a blink keeps the look.

## Aim at the cursor

```cpp
if (auto ray = pointerRay())
    if (auto hit = cast(ray->origin, ray->direction, 100.0f)) aimAt(hit->point);
```

## Shoot, or see whether something is in the way

`cast` finds the first thing that a line meets, past the entity that asks, or the one that its `QueryFilter` says to `ignore`, such as who holds the gun ([Queries](../physics/using.md#queries)). [`push`](../physics/using.md#pushing) moves it as the shot would:

```cpp
if (auto hit = cast(eye, forward, range)) push(hit->entity, forward * power, hit->point);
```

## Make a prefab appear

With a `PrefabRef impact;` field, `instantiateOn(impact, hit->entity, hit->point, hit->normal);` makes one where the line hit, facing in and riding a body that moves. `instantiate(impact, at)` makes one anywhere, `instantiate(sword, at, hand)` one in a hand, `keepNewest(made, most)` keeps the newest `most`, and the server's `instantiateShared` one for all.

## Do it later, or wait between two

`destroyAfter(lifetime);` removes the entity after that time. `after(2.0f, [this] { openGate(); });` calls your code later, unless the behavior is gone by then. A cooldown is a member that counts down in the tick:

```cpp
m_wait = std::max(0.0f, m_wait - dt);
if (m_wait > 0.0f || !pressed("Fire")) return;
fire();
m_wait = cooldown;
```
