# Physics in a game

This page is for anyone who gives things in a game a body. It says what each kind of body does, how a character walks and climbs, when bodies sleep, how your code hears of a hit, and what a ragdoll is. Read it when something should fall, collide or walk.

Physics runs in the Simulation stage of a tick, after the behaviors ([the frame, step by step](../core/frame.md#stages)), and the character controller right after it. [Inside physics](inside.md) says how the engine runs a tick.

## Components

The components are plain data under `src/engine/ecs/component/physics/`. The [reference](../reference/components.md#physics) lists every field with its default and its range. This section says what the fields cannot.

### Rigidbody

`Rigidbody` says how the entity moves, and its `motion` says what moves it: the physics (`Dynamic`), your project (`Kinematic`) or nothing (`Static`). A behavior, an animation clip or the entity's parent moves a kinematic body. The engine measures its velocity from how it moved, so a moving platform pushes what it meets and carries what stands on it.

To put a body somewhere, instead of moving it there:

- For a kinematic body, write its `Transform` and call `Rigidbody::markTeleport`. Otherwise the engine takes the jump for a speed.
- For a dynamic body, write its `Transform` and set its velocities to what it should leave with. Call `Rigidbody::wake` too, if it may sleep.

**Mass.** The engine works out how the mass is spread from `mass` and the `Collider` on every tick, so an edit takes effect by itself. A dynamic body turns about its center of mass, wherever its origin is. Its `linearVelocity` is the velocity of its origin, and its `angularVelocity` is its spin about the origin.

**Layers.** A body's `layer` is one bit, and `collidesWith` is a mask of such bits. Two bodies collide only if the layer of each is in the mask of the other. A body on layer 0 collides with nothing, so this turns collision off while its collider is still drawn.

**Material.** The damping, `restitution`, `friction`, `gravityScale`, `freezeRotation` and `canSleep` go to the physics library as they are. The notes on its `Physics::Body` (`modules/vkmPhysics/vkm_physics/body.h`) say exactly what each does.

**What holds it.** After each tick, `supportNormal` is the direction of the contact that points most upward, and `blockNormal` of the one that is most horizontal. `supportBody` is what pushes the body upward there, or null when nothing touches it. So a character that stands at a wall is held by the floor and blocked by the wall.

**What the physics cannot take.** The engine leaves a body out of the tick, and logs it once, when it has:

- a mass that is not positive,
- a box less than two centimeters across, or a capsule less than two centimeters thick (`Physics::MIN_SIZE`),
- gravity stronger than about 2 g, once the body's `gravityScale` is applied,
- a place more than a kilometer from the world's origin along an axis (`Physics::MAX_EXTENT`),
- a speed above a kilometer a second.

vkmPhysics' `docs/how-it-works.md` has every limit and its reason, under "The domain".

### Collider

`Collider` is one or more parts in the entity's frame. Each part is a `Box`, a `Capsule`, a `Mesh` or a `Terrain`.

- **The `Transform`'s scale does not count.** When you scale an entity in the editor, the editor writes the new sizes into the parts.
- **A mesh part meets boxes and capsules, never another mesh.** So a mesh is for walls and floors: a dynamic body that wears one falls through a floor made of a mesh.
- **A terrain part** collides with the ground of the entity's terrain, as it is drawn.
- **A trigger** (`isTrigger`) never notices a static body, or it would report the floor.

### Joint

`Joint` ties its entity's body to another one, `connected`, at a point (`Point`) or a length apart (`Distance`). When `connected` has no `Rigidbody`, the joint holds to that entity's place in the world. A joint has no limits on its angle and no motor.

- **`holdTorque` holds the angle like a muscle.** It is the most torque, in newton-meters, that the joint spends to keep the two bodies at the angle they had when it first moved them. For a ragdoll, that is the pose it had when it became active. A limb held this way sags under a weight that it cannot carry, and does not snap back. `holdHertz` says how fast the torque brings the angle back, as a spring's frequency: a stiffer hold sags less under a load. A ragdoll keeps vkmPhysics' default.
- **`stiffness` is no spring constant.** It says how much of any drift between the anchors the joint closes: at 1 as fast as a joint can, at 0 not at all, though the two anchors still move together. No value of it makes a joint unstable, and it means the same at any number of sub-steps.
- **A `Distance` joint is fastened on its body.** Its anchor on a dynamic body that can turn lies inside the box around that body's collider. The physics leaves out a joint that does not, and logs it once.

### Other components

[`CharacterController`](#the-character-controller) and [`Ragdoll`](#ragdolls) have sections of their own. `Buoyancy` floats a dynamic body on [water](../water.md).

### The scene's settings

A scene saves its `PhysicsSettings` (`Scene::physics()`): the gravity and `subSteps`. The physics moves bodies in steps of at most a sixtieth of a second (`Physics::MAX_DT`), so a tick at 60 ticks a second is one step, and at 30 it is two. `subSteps` is the number of smaller steps that each of them is split into, from `Physics::MIN_SUB_STEPS`, where a scene starts, to `PhysicsSettings::MAX_SUB_STEPS`. More of them hold heavier loads and cost more.

## The character controller

The controller drives each `CharacterController` whose body is `Dynamic` and is simulated on this computer. It runs after the physics step, as it reads that step's contacts, so what a behavior sets in `onFixedUpdate`, such as `moveInput` or `jumpRequested`, moves the body from the next tick. Each tick, it does three things:

- It decides whether the character is `grounded`: whether it stands on something no steeper than `maxSlopeAngle`.
- It steers the body's velocity toward `moveInput`, by no more than `acceleration`. Only the level part of `moveInput` counts, on a slope as on the flat.
- It jumps, when a jump was asked for and the character is grounded.

It writes the velocity, **never the position**. The physics decides where the body goes, so a character cannot walk through a wall.

The character needs an enabled capsule collider, as without one it cannot climb a step, crouch or ride, and it needs `freezeRotation`, as contacts topple it otherwise. The engine warns once while either is missing.

- **Ground**: steering follows the slope, up and down. The character stays grounded over a crest, down a slope and after a hard landing. It falls off any drop taller than `stepHeight`.
- **Jumps and throws**: while `jumping` is set, the character rises from a jump, a pad or a blast, and is not grounded until it stops rising.
- **Walls**: a surface steeper than `maxSlopeAngle` is a wall. The part of `moveInput` that pushes into it is removed, so the character slides along the wall.
- **Steps**: the character climbs an edge up to `stepHeight`, if there is room above and ground to walk on behind it. A taller edge is a wall. A climb of the whole `stepHeight` takes `stepClimbTime`. It ends when the feet are up, when nothing is asked of the character any more, or at the first tick that brought them no higher, as when a ceiling is in the way.
- **Knockback**: with `knockbackDrag` above zero, a speed nobody steered, such as a blast's, carries the character on and fades at that rate. Meanwhile the character steers only as it does in the air (`airControl`). At zero, steering takes the speed away.
- **Crouching**: while `crouching` is set, the first capsule is shortened to `crouchHeight`, and the feet stay where they are. Once it is off, the character stands up as soon as there is room, and is `crouched` until then.
- **Riding**: a character on a moving body is carried at `groundVelocity`, the body's spin included, and steers relative to it. Turning the view along (`groundSpin`) is up to the game.
- **Climbing**: the game sets `climbing` and `climbNormal` on every tick in which the character holds a ladder or a ledge. The flag is cleared after each tick, so a character that is let go falls. While it holds on, gravity does not pull it, pushing into the face climbs at up to `climbSpeed`, and a jump leaps off.

`measuredSpeed` is the horizontal speed that steering gave the character, for choosing a walking clip.

## Sleeping

A body at rest falls asleep together with everything it touches, and `Rigidbody::sleeping` says so. Falling asleep ends no contact.

Such a group wakes by itself when:

- a moving body touches it, dynamic or kinematic,
- your code gives one of its bodies a velocity,
- nothing holds it up any more,
- the ground under it changes: a terrain's heights, or a mesh or terrain collider that gets another mesh, scale or terrain, or is added or removed.

Some changes wake nothing. A static body that your code moves does not, nor does a box or capsule collider that your code changes. A body that then lies inside the other, or hangs where something else still holds it, sleeps on until your code calls `Rigidbody::wake`. So does a sleeping body that your code moves without giving it a velocity.

Turn `canSleep` off for a body that must react while it rests, such as a character.

## Events

A behavior hears of its own entity's contacts through its hooks, such as `onCollisionEnter` and `onTriggerExit` ([scripting](../script/using.md#your-first-behavior)). Code that wants those of every body subscribes to `CollisionEvent` and `TriggerEvent` (`system/physics/physics_events.h`). Every pair that touches brings one in each tick, whose phase is **Began**, **Stayed** or **Ended**.

- While a sleeping body touches another sleeping or static one, no Stayed is sent.
- The events of a tick come in the same order on every computer.
- They are queued, so a listener runs after the tick and never while the bodies move ([events](../core/events.md)).
- A tick that a client runs again for the network sends no events a second time.

To see the contacts, turn on **Contacts** under View > Show in the editor's viewport.

## Queries

A query asks where things are and moves nothing. `raycast`, `spherecast` and `overlapSphere` (`system/physics/query.h`) read the scene itself, so they answer for where the bodies are now. A ray gives the nearest thing it hits, or nothing.

- A behavior calls its own `cast` and `overlapSphere`, which leave out its own entity.
- `QueryParts` is for many rays at one moment. It looks for the bodies once and casts every ray against them.
- `QueryFilter` says which bodies a query sees: by layer, by motion, with or without triggers. A collider that is turned off is never seen.

## Ragdolls

A ragdoll lets the physics move a character's bones. `buildRagdoll` (`system/physics/authoring/ragdoll_build.h`) makes one from the character's skeleton, and `clearRagdoll` removes it. The inspector's Ragdoll card does the same.

**The bodies.** Each bone gets a capsule body on the layer `Ragdoll::BONE_LAYER`. The capsule's thickness is a share of the bone's length (`RagdollSettings::thickness`). A bone that has no child, or is too short for a capsule that the physics takes (`Physics::MIN_SIZE`), gets no body and follows its parent: on most rigs these are the fingers and toes. The root always gets a body if any other bone does, so the bodies hang together. The bones collide neither with one another nor with the character's own collider.

**The joints.** Point joints tie the bodies, and each holds its angle like a muscle (`RagdollSettings::muscle`). Without it, a knee folds either way.

**The mass.** You say what the rig is, as its names cannot: `RagdollSettings::weighing`, or **Weighed As** on the card.

- **A person** is weighed as people are. A table (de Leva) says which share of the whole `mass` each part of a body has: the head, three parts of the trunk, and each limb.
    - The name of a bone, in the way the common humanoid rigs name them, says which part it belongs to. A bone without such a name belongs to its parent's part, and a root without one to the pelvis.
    - The bones of one part split its share by their volume. A hand too short for a body is carried by its forearm.
    - When the rig has no bone in a part of the trunk, the other parts of the trunk share its mass, each in proportion to its own.
- **Any other rig**, such as a creature's, is weighed by the volume of its bones. No body weighs less than a third of one it is jointed to, because a joint of vkmPhysics carries up to three times its body's weight (`Physics::MAX_JOINT_LOAD`).
- **A person whose names say too little** is weighed by volume too, and the log says so. This happens when its names leave out the head, the trunk, the arms or the legs.

**While a clip plays**, the bones are hitboxes, whatever their `motion` says (`isPosedByAnimation`). They follow the pose and make no contacts, but queries find them.

**While the ragdoll is active** (`Ragdoll::active`), the physics moves the bones and they pose the character ([animation](../animation/using.md)). The bones start with the pose and the speed that the clip gave them.

**What it can carry.** A ragdoll that is let go falls and lies held together. One that hangs by a single bone, such as a hand on a ledge or the neck, may come apart. Some of its joints then carry from several to hundreds of times their body's weight, which is more than the physics promises to hold (vkmPhysics' `docs/how-it-works.md`, "The domain").

**The rig's scale** is built into the bones (`rigScale`). If you scale the rig afterwards, build the ragdoll again: every body would be in the wrong place. The engine logs it. Scaling a single bone in a clip is fine.

**Queries.** A query that ignores the character (`QueryFilter::ignore`) ignores its bones too, so a character that casts a ray from its own eye sees past them.
