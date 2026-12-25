# Entities and components

The world of a game is a scene full of things: a player, a lamp, a hill, a button. This part holds that scene. Read this page first, as every other part reads or changes what the scene holds.

## The ideas

- **A scene** (`Scene`) is the whole world that is loaded now. It holds every entity, the components on them, and the settings for the world as a whole, such as gravity and the sky.
- **An entity** is one thing in the world. It has no data of its own: an `EntityId` only names it.
- **A component** is a piece of data on an entity, and it says one thing about it. A `Transform` says where it stands, a `Mesh` says what it looks like, a `Light` makes it shine. An entity holds at most one of each type.
- **A system** is the code that gives components their meaning. It runs once a tick or once a frame, over every entity that holds the components it works on.
- **A query** is how code finds entities. It names some components, and gets each entity that has them all.
- **A hierarchy** is entities with parents and children. A child moves with its parent, and is hidden and destroyed with it.

So a thing in a game is the sum of its components. A crate has a place, a mesh and a body, and a crate that plays a sound has one component more. You add a kind of thing by choosing components, not by writing a class for it.

## Entities

```cpp
EntityId entity = scene.createEntity();
bool     alive  = scene.isAlive(entity);
scene.destroyEntity(entity);              // and every entity below it
```

An id is good for as long as its world stands. When an entity is destroyed, its id never comes to mean another one, so `isAlive` can always be asked. When an undo or the end of a play session brings the entity back, it comes back under the same id. An id means nothing outside its world. In the next one, which `loadScene()` or `restartScene()` makes, the same id may name another entity. A scene file, a prefab and the network each have a name of their own for an entity ([names in a file](io/inside.md#componentserializer)).

`destroyEntity` also destroys everything below the entity. To keep a child, [move it out](ecs/hierarchy.md#changing-it) first. In a behavior, use its own `destroy()`, which waits until every behavior has run.

## Components

```cpp
Transform placed;
placed.position = {1.0f, 2.0f, 3.0f};
scene.add(entity, std::move(placed));

Transform& transform = scene.get<Transform>(entity);     // it must have one
Light*     light     = scene.tryGet<Light>(entity);      // null when it has none
bool       hasMesh   = scene.has<Mesh>(entity);
scene.remove<Mesh>(entity);
```

Any plain struct that can be copied can be a component. It needs no base class and no registration. A game gives an entity one of its own by code ([Where a value lives](script/using.md#where-a-value-lives)). To send it to the other players, [replicate it](net/using.md#what-replicates).

Do not keep the reference that `get` gives you. Adding or removing a component of that type may move it. Keep the entity's id and ask again.

Lengths are in meters and times in seconds. Angles are in radians, which the inspector shows in degrees. The few fields that hold degrees say so in their tip.

Some things have no component where you may look for one:

- **A skinned mesh** is an ordinary `Mesh`. Its asset holds the bones' weights, and the nearest `Animator` at or above it gives the pose ([animation](animation.md)).
- **The world's settings** are the scene's own: `Scene::physics()` and `Scene::environment()`. They are saved with it.
- **What a system works out for the whole world**, such as the water's surface, is a state of the scene: `Scene::state<T>()`. It is never saved.

## Queries

```cpp
scene.forEach<Mesh, Transform>([](EntityId id, Mesh& mesh, Transform& transform) {
    // every entity that has both
});
```

- **Put the rarest component first.** The query visits every entity that has the first one, and then asks for the others.
- **Do not add, remove, create or destroy inside a query.** Collect the ids, and act after it.
- **For a hot loop** in the engine, `Scene::storage` gives all components of one type as one array, which a system may also walk on several threads.

## How the scene keeps them

Each component type has its own `SparseSet`, which a `TypeRegistry` finds by `typeId<T>()`. So a new type needs no change to `Scene`. A `SlotAllocator` hands out the entities' slots. A scene file holds slots, and the loader makes each entity again at its own slot (`Scene::createEntityAt`). So a saved reference needs no remap. A component's references are read off its reflected fields (`ecs/references.h`).

## What it talks to

Every part works on the scene, so only the closest are here.

- **[io](io.md)** fills a scene from a file, and saves it.
- **[script](script.md)** runs your behaviors, each on an entity. A behavior reaches its scene with `scene()`.
- **[editor](editor.md)** shows the scene as a tree, and each component as a card.
- **[net](net.md)** copies the server's entities to each player.
- **[resource](resource.md)** holds the meshes and textures. A component only names them.

## Go deeper

| To | Read |
|---|---|
| Give an entity a parent, walk its children, hide it, or find where it stands in the world | [Hierarchy](ecs/hierarchy.md) |
| See every component and its fields | [Components](reference/components.md) |
| Add a component of your own, to a game or to the engine | [Where a value lives](script/using.md#where-a-value-lives), [Add a component to the engine](recipes/add-a-component.md) |
| Place things in a scene, and make a prefab of them | [Scenes and prefabs](io.md) |

## Where the code is

- `src/engine/ecs/` holds the scene. Open `scene.h` and `entity.h` first. `hierarchy_operations.h` changes and walks the hierarchy.
- `src/engine/ecs/component/` holds the components, in a folder for each subject: `scene/`, `render/`, `light/`, `physics/`, `ui/` and the rest.
- `src/engine/ecs/settings/` holds the world's settings.
- `src/engine/base/container/` holds what the scene is made of: `SparseSet`, `SlotAllocator` and `TypeRegistry`.
- `src/engine/system/hierarchy/` holds the system that works out where each child stands, and what is hidden.
