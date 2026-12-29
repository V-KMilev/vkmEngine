# Hierarchy

An entity can have a parent, and then it moves, hides and goes with that parent. This page says how to link entities, how to walk them, how to hide a part of the world, and how to find where something stands. Read it when a thing in your game is made of several entities.

## Changing it

```cpp
HierarchyOperations::setParent(scene(), lantern, cart);  // ecs/hierarchy_operations.h
get<Transform>(lantern).position = {0.0f, 1.2f, 0.0f};   // its place on the cart
```

`setParent` puts a child under a parent, after its other children or in front of one you name. `removeFromParent` takes it out again, so that it has no parent.

`setParent` logs a warning and changes nothing when the new parent is below the child. A dead entity at either end, or an entity as its own parent, is a mistake in the code: a build with asserts stops there, and any other logs an error and changes nothing.

`setParent` leaves the child's `Transform` as it is, so the child's place in the world changes: its numbers now count from the new parent. To keep it where it stands, take its `Transform` from the old parent to the new one with `localTransformUnder`:

```cpp
const EntityId shelf = HierarchyOperations::parentOf(scene(), lantern);
Transform& at = get<Transform>(lantern);
at = HierarchyOperations::localTransformUnder(scene(), cart, at, shelf);
HierarchyOperations::setParent(scene(), lantern, cart);
```

Null in the place of either parent stands for the world, so a child that `removeFromParent` takes out goes the same way.

To bring a point or a direction into an entity's space, or out of it, use `spaceOf`, which gives both ways:

```cpp
const HierarchyOperations::Space deck = HierarchyOperations::spaceOf(scene(), cart);
const glm::vec3 onCart(deck.fromWorld * glm::vec4(point, 1.0f));  // a point of the world, as the cart has it
const glm::vec3 again(deck.toWorld * glm::vec4(onCart, 1.0f));    // and back
```

Never take the inverse of an entity's world matrix yourself: while the entity is scaled to 0 on an axis, or a parent above it is, there is none. `spaceOf` and `localTransformUnder` count that axis as 1, so what they place stands right once the axis is at 1 again. The physics places bodies with `bodySpaceOf`, which counts an axis as 1 as soon as [bodies wait for it](../physics/using.md#collider).

The link is not sent over the network: each computer of a networked game sets it ([what does not replicate](../net/using.md#what-does-not-replicate)).

Children keep their order. Every walk visits them in it, and the editor lists them in it. On a UI canvas the last one is drawn on top. Saving and prefabs keep the order too.

## Walking it

The same namespace has the walks: the parent, the children, the ancestors, and the nearest entity at or below another, or at or above it, that holds a component. `collectSubtree` gives an entity and everything below it, parents first. To do something to each part of an entity, walk its subtree and not the whole scene. To show or hide it no walk is needed ([hiding](#hiding)). A behavior has the walk for the parts that hold a component:

```cpp
forEachPartWith<Animation>([](EntityId, Animation& leaf) { leaf.playing = true; });
```

## Hiding

`Hidden` (`src/engine/ecs/component/scene/hidden.h`) keeps an entity and everything below it out of sight and hearing:

- Its meshes and terrain are culled, and its lights and decals are left out of the frame.
- Its emitters keep no particles, and its sounds are silent.
- Its canvases and UI elements are not laid out. So they draw nothing, take no pointer and pause nothing.
- The debug view draws no helper for it, but for its colliders and joints.

It hides only what is seen and heard. Bodies still collide, behaviors run, animation plays and a camera below it still looks. A reflection probe or an irradiance volume keeps what it captured. `Hidden` is a component like any other, so a scene and a prefab save it. A behavior hides and shows a part with `setHidden`:

```cpp
setHidden(findPart("Bulb"), true);
setHidden(findPart("Lit"), false);
```

What was hidden comes back as it was. A sound that was playing starts again from its beginning, and a sound that plays on start begins when it is first shown. An emitter starts empty, and fires a burst that came due while it was hidden. A [one-off effect](../particle.md#making-an-effect) that had already fired is gone. `Hidden` is not sent over the network: each computer of a networked game hides what its own game code says.

This is the only way to hide: a mesh, a light, a decal or a canvas has no flag of its own. Once a frame `HierarchySystem` gathers everything hidden into the frame's `HiddenSet` (`FrameProducts::hidden`). In the editor, while the world is open to edits, that set also holds what the author hid with the eye in the hierarchy panel ([editor](../editor/using.md#the-view)). Every system that draws, lights or plays sound asks this one set. Code that runs before the set is gathered, or outside a frame, asks `isHidden(scene, entity)`, which walks up from the entity. `SkySystem` does so when it looks for the sun that is the key light.

## Reading a world pose

There are two answers to where an entity stands, and they differ while something moves:

- **As the scene stands now.** `computeWorldMatrix` walks up the parents and multiplies their matrices. A behavior's `worldPosition(other)` and `worldRotation(other)` answer this way.
- **As this frame worked it out.** `resolvedWorldMatrix`, `resolvedWorldPosition` and the others in `ecs/component/scene/world_transform.h` read what `HierarchySystem` last wrote. That costs less, but in a hierarchy a `Transform` written since shows there only in the next frame.

## When world poses are worked out

Once a frame, after the simulation and before the cull, `HierarchySystem` works out the world matrix of each entity that has a parent or children, and keeps it in the entity's `WorldTransform`. An entity with neither has no `WorldTransform`, as its `Transform` already says where it stands in the world.

The system works out a hierarchy one level at a time, from its roots down. The entities of one level are worked out in parallel (`parallelFor`). An entity with no `Transform` counts as the identity, and its children build on that.

There is no dirty flag. Every entity in a hierarchy is worked out in every frame. A flag would say a second time whether a matrix is current, and one forgotten write would make it false.

## How the links are kept

`HierarchyOperations` (`src/engine/ecs/hierarchy_operations.h`) is the only way to change who is whose parent: `Scene::remove` does not compile for a `Hierarchy` or a `WorldTransform`. An entity with no parent and no children is in no hierarchy, so a parent that loses its last child leaves it too.

A chain of parents may be as long as memory allows. Every walk over a hierarchy is a loop, never a recursion, so a long chain cannot run out of stack. `setParent` looks for a parent below the child only when the child has children of its own, so a chain built leaf by leaf costs no more for its length.
