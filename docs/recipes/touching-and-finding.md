# Touching and finding

How to react when things touch, and how to find one entity from another. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## React to a hit

Both things need a `Collider` and a `Rigidbody`. On one that stays put, set **Motion** to **Static**. A bullet is too fast for this: in one tick it can pass a **Dynamic** body it should hit, so [shoot it with `cast`](moving-and-acting.md#shoot-or-see-whether-something-is-in-the-way).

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

`overlapSphere` finds whatever the sphere touches, and not only what has its center inside. A `QueryFilter` limits it to some layers ([Queries](../physics/using.md#queries)). To show it, `instantiate(blast, Transform{at});` with a `PrefabRef blast;` field on the [ready-made explosion](../editor/using.md#creating).

## Find one thing, by its behavior or its name

`m_game = findInScene<Director>();` in `onStart` finds the one behavior of that type in the scene. You may keep the pointer for as long as its entity lives.

`m_door = findNamed("Door");` looks through the whole scene. `findPart("Lid")` looks on this entity and below it, so every copy of a prefab finds its own. The log names once what neither finds.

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
