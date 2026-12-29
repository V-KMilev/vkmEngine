# Touching and finding

How to react when things touch, and how to find one entity from another. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## React to a hit

Both things need a `Collider` and a `Rigidbody`. On one that stays put, set **Motion** to **Static**. A shot is no body but a [`cast`](moving-and-acting.md#shoot-or-see-whether-something-is-in-the-way): a body as fast as a bullet flies through a **Dynamic** one, which hears of it and does not stop it.

```cpp
void Boulder::onCollisionEnter(const Collision& hit) {
    if (Health* health = findBehavior<Health>(hit.other)) health->damage(10.0f);
}
```

## Pick something up

Give the coin a **Static** `Rigidbody` and tick **Is Trigger** on its `Collider`, so that it only notices:

```cpp
void Coin::onTriggerEnter(EntityId other) {
    if (!findBehavior<Player>(other)) return;
    playSound(ding);
    destroy();
}
```

## Push what is near an explosion

```cpp
std::vector<EntityId> nearby;
overlapSphere(at, radius, nearby);
for (EntityId e : nearby) push(e, outFrom(at, e) * power, at);
```

`overlapSphere` finds whatever the sphere touches. A `QueryFilter` limits it to some layers ([Queries](../physics/using.md#queries)). To show it, `instantiate(blast, Transform{at});` with a `PrefabRef blast;` field on the [ready-made explosion](../editor/using.md#creating).

## Find one thing, by its behavior or its name

- **Picked in the inspector:** with a field `EntityId opens;` and its row `VKM_F(opens)`, each lever has a door of its own, and `if (Door* door = findBehavior<Door>(opens)) door->open();` opens it.
- **By its behavior:** `m_game = findInScene<Director>();` in `onStart`, to keep while its entity lives.
- **By its name:** `findNamed("Exit")` finds the first of that name in the scene. `findPart("Lid")` looks on this entity and below it, so every copy of a prefab finds its own. The log names once what neither finds.

## Find the nearest of a kind

`forEachBehavior` visits every one in the scene. Light the Town finds the lamp to light this way:

<!-- snippet: ../../examples/light_the_town/src/walker.cpp -->
```cpp
    forEachBehavior<Lamp>([&](EntityId id, Lamp& lamp) {
        const float away = glm::length(worldPosition(id) - worldPosition());
        if (lamp.lit() || away > best) return;
        nearest = &lamp;
        best    = away;
    });
```
