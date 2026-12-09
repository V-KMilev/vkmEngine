# Physics

Physics makes things fall, collide, stack and roll, and it walks the characters of a game. You say what is solid and how heavy it is, and the engine moves it. Read this page before you give anything a body, or before you change how bodies move.

## The ideas

- **A body** is an entity with a `Rigidbody` and a `Collider`. The `Rigidbody` says how it moves: its mass, its speed, its friction. The `Collider` says what shape it has.
- **A body moves in one of three ways.** A dynamic body falls and is pushed. A kinematic body goes where your code or an animation puts it, and pushes what it meets. A static body never moves: walls and floors.
- **A collider has parts:** boxes, capsules, a mesh or a terrain. A trigger is a collider that stops nothing and only says what is inside it.
- **Contacts are events.** When two bodies touch, stay together or part, the engine says so, and a behavior has a hook for each.
- **A joint** ties two bodies together, at a point or at a distance: a door's hinge, a rope, a doll's limbs.
- **A character controller** moves a person. Your code says which way to go, and the controller deals with slopes, steps, walls, jumps and ladders.
- **A query** asks the world a question without moving anything: what a ray hits, or what lies near a point.
- **A body at rest sleeps.** The engine spends almost nothing on it until something moves it.

## How a tick goes

Physics runs in ticks, not in frames. Each tick, the engine copies the bodies out of the scene and hands them to vkmPhysics, the library that does the work. The library finds what touches, works out the pushes and moves the bodies. The engine writes the answer back and reports the contacts. Then the character controller reads what each character stands on.

The same world always gives the same result, bit for bit, on any number of threads. Network play depends on this: a client runs its ticks again when the server corrects it, and must arrive where the server did. So steer a body in a tick, never in a frame.

A frame usually falls between two ticks. The engine draws each moving body where it would be at that moment, so movement looks smooth at any frame rate.

## What it talks to

- **[script](script.md)** runs before physics in a tick. It sets speeds and asks characters to move, and hears of the contacts once the tick is over.
- **[animation](animation.md)** also runs before. It moves kinematic bodies, and gives its pose to a doll's limbs.
- **[water](water.md)** lifts and carries the bodies that float.
- **[terrain](terrain.md)** and **[resource](resource.md)** give the ground and the meshes that bodies stand on.
- **[net](net.md)** decides which bodies this computer may move.
- **[render](render.md)** reads where each entity stands. A camera that follows a character also asks physics for the walls in its way.

## Go deeper

| To | Read |
|---|---|
| Give things bodies, move a character, tune joints, build a ragdoll | [Physics in a game](physics/using.md) |
| Change how the engine runs a tick, draws between ticks or wakes bodies | [Inside physics](physics/inside.md) |
| See every field of a body, a collider or a joint | [Components](reference/components.md#physics) |
| React to a hit, pick something up, push what is near | [Touching and finding](recipes/touching-and-finding.md) |
| Know how bodies are solved | vkmPhysics' own guide, `modules/vkmPhysics/docs/how-it-works.md` |

## Where the code is

- `src/engine/system/physics/` holds the systems: `physics_system.h` runs the tick and reports the contacts, `physics_events.h` says what a contact tells, `character_controller_system.h` walks characters, `ragdoll_system.h` poses dolls, and `query.h` has the queries. `authoring/` fits colliders to a mesh and builds ragdolls.
- `src/engine/ecs/component/physics/` holds the components.
- `src/engine/ecs/settings/physics_settings.h` holds what a scene sets for all its bodies, such as gravity.
- `modules/vkmPhysics/` is the library. It knows nothing of the engine.
