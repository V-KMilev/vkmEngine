# Physics in a game

This page is for anyone who gives things in a game a body. It says what each kind of body does, how a character walks and climbs, when bodies sleep, how your code hears of a hit, and what a ragdoll is. Read it when something should fall, collide or walk.

Physics runs in the Simulation stage of a tick, after the behaviors ([the frame, step by step](../core/frame.md#stages)), and the character controller right after it. [Inside physics](inside.md) says how the engine runs a tick.

## Components

The components are plain data under `src/engine/ecs/component/physics/`. The [reference](../reference/components.md#physics) lists every field with its default and its range. This section says what the fields cannot.

### Rigidbody

`Rigidbody` says how the entity moves, and its `motion` says what moves it: the physics (`Dynamic`), your project (`Kinematic`) or nothing (`Static`). A behavior, an animation clip or the entity's parent moves a kinematic body. The engine measures its velocity from how it moved, so a moving platform pushes what it meets and carries what stands on it.

**A platform that goes back and forth** is a kinematic body whose behavior writes its `Transform` in the tick: `get<Transform>().position = m_start + way * static_cast<float>(std::sin(playTime()));`. A [character](#the-character-controller) on it steers relative to it by itself. Where you steer a body by its own speed, count that from the platform's. Keep loose things that ride on it out of it in the Hierarchy: its parent and the friction would both move a dynamic body below it, and it runs ahead.

**Mass.** The engine works out how the mass is spread from `mass` and the `Collider` on every tick, so an edit takes effect by itself. A dynamic body turns about its center of mass, wherever its origin is. Its `linearVelocity` is the velocity of its origin, and its `angularVelocity` is its spin about the origin.

**Layers.** A body's `layer` is one bit, and `collidesWith` is a mask of such bits. Two bodies collide only if the layer of each is in the mask of the other. A body on layer 0 collides with nothing, so this turns collision off while its collider is still drawn. The bones of a [ragdoll](#ragdolls) are on the second layer, **Layer 2** in the editor, and its character passes through all that is on it, so put nothing else there.

**Material.** The damping, `restitution`, `friction`, `gravityScale`, `freezeRotation` and `canSleep` go to the physics library as they are. The notes on its `Physics::Body` (`modules/vkmPhysics/vkm_physics/body.h`) say exactly what each does.

**Belts.** `surfaceVelocity` makes the body's surface run along itself, as a conveyor's or a moving walkway's does. It is in the body's own axes, so a belt turned in the editor runs its own way, and the body may be static. It carries what lies on it as fast as their friction allows, and keeps it awake: a crate that a stop holds on a running belt never sleeps, and rests once the belt is set to zero. A character on a belt is carried at the belt's speed and walks relative to it. Like `friction`, it is not sent over the network: each end reads it from the scene.

**What holds it.** After each tick, `supportNormal` is the direction of the contact that points most upward, and `blockNormal` of the most horizontal one that can block its way, which a loose body that lies on top of it does not. `supportBody` is what pushes the body upward there, or null when nothing touches it. On a raft that only water holds, it is what lies on top, and `supportNormal` points down. So a character that stands at a wall is held by the floor and blocked by the wall.

**Stacks.** Crates set down on one another with gaps of a few millimeters settle where they come to rest, without dropping into each other first. A stack of crates that may sleep stands up to a height that grows with their size, and more `subSteps` ([the scene's settings](#the-scenes-settings)) or a heavier crate at the bottom let it stand taller. A taller one may fall over by itself, and so may one of half that height with `canSleep` off (vkmPhysics' `docs/how-it-works.md`, "What keeps a stack standing"). A body sinks into what it stands on by a little for each of its own weights it carries, so give what a character stands on at least a thirtieth of the character's mass (`Physics::MAX_CONTACT_LOAD`).

**What the physics cannot take.** The engine leaves a body out of the tick when it has one of these. The log names the first such body, and no other while one is left out:

- a mesh or terrain part while it is `Dynamic`,
- a mass that is not positive,
- a box less than two centimeters across, or a capsule less than two centimeters thick (`Physics::MIN_SIZE`),
- gravity stronger than 30 m/s^2, about 3 g, once the body's `gravityScale` is applied,
- a place more than a kilometer from the world's origin along an axis (`Physics::MAX_EXTENT`),
- a speed above a kilometer a second, or a surface that runs faster.

vkmPhysics' `docs/how-it-works.md` has every limit and its reason, under "The domain".

### Pushing

`push` gives a body an impulse at a point of the world, as a shot, a kick or a blast does (`system/physics/push.h`; every behavior has it):

```cpp
if (auto hit = cast(eye, forward, range)) push(hit->entity, forward * power, hit->point);
```

The body speeds up by the impulse over its mass, and a push that does not go through its center of mass spins it too. Only a `Dynamic` body takes one. A character never spins: the speed throws it or shoves it ([the character controller](#the-character-controller)).

### Teleporting

To put a body somewhere instead of moving it there, call `teleport` with a place in the world (`system/physics/teleport.h`; every behavior has it). It moves the entity and everything below it at once:

- **Every body among them is at rest and awake**, and a character forgets its ground, its coast and a jump asked for. To let one leave with a speed, set its velocity after the call.
- **The player's look turns with it.** A `FollowCamera` on the body cuts to the new place, and looks the way the rotation you give faces. For a move that keeps the look, such as a blink, clear the body's `teleportFacing` after the call.
- **Every end of a network game draws it as a cut**, not as a slide across.
- **An emitter that it carries leaves no particles along the way.**

`Rigidbody::markTeleport` is what it marks each body with. Call that yourself only when you write a kinematic body's `Transform` by hand, or the engine takes the jump for a speed.

### Collider

A `Collider` does nothing without a `Rigidbody` on the same entity. It is one or more parts in the entity's frame. Each part is a `Box`, a `Capsule`, a `Mesh` or a `Terrain`. The Inspector shows the values of each. Add Part puts a new one last, and where there are several, each has a cross that takes it out.

- **The `Transform`'s scale does not count.** The size of a part is that of the world, in meters: a cube scaled to 4 needs a box whose `halfExtents` are 2. When you scale an entity in the editor, the editor writes the new sizes into the parts. Only a parent scaled to nothing, or nearly so, counts. A dynamic body waits while an axis of a parent above it is at 0, or while the thinnest axes of all of them, multiplied together, come to less than about 1/2,900. It then neither moves nor touches anything, and goes on from where it was once that axis has a size again.
- **A mesh part meets boxes and capsules, never another mesh.** So a mesh is for walls and floors, and the physics takes no `Dynamic` body that has one. For a body that falls, fill the mesh with boxes: the editor's [Fit to Mesh](../editor/using.md#the-view) does that.
- **A terrain part** collides with the ground of the entity's terrain, as it is drawn.
- **A trigger** (`isTrigger`) never notices a static body, or it would report the floor. One made of a mesh is hollow: it notices what touches its surface, not what is wholly inside. Make a zone of boxes and capsules.

### Joint

`Joint` ties its entity's body to another one, `connected`, at a point (`Point`) or a length apart (`Distance`). When `connected` has no `Rigidbody`, the joint holds to that entity's place in the world. A joint has no limits on its angle and no motor.

- **`holdTorque` holds the angle like a muscle.** It is the most torque, in newton-meters, that the joint spends to keep the two bodies at the angle they had when it first moved them. For a ragdoll, that is the pose it had when it became active. A limb held this way sags under a weight that it cannot carry, and does not snap back. `holdHertz` says how fast the torque brings the angle back, as a spring's frequency: a stiffer hold sags less under a load. A ragdoll keeps vkmPhysics' default.
- **`stiffness` is no spring constant.** It says how much of any drift between the anchors the joint closes: at 1 as fast as a joint can, at 0 not at all, though the two anchors still move together. No value of it makes a joint unstable, and it means the same at any number of sub-steps.
- **A `Distance` joint is fastened on its body.** Its anchor on a dynamic body that can turn lies inside the box around that body's collider. The physics leaves out a joint that does not, and the log names the first.

### Other components

[`CharacterController`](#the-character-controller) and [`Ragdoll`](#ragdolls) have sections of their own. `Buoyancy` floats a dynamic body on [water](../water.md).

### The scene's settings

A scene saves its `PhysicsSettings` (`Scene::physics()`): the gravity and `subSteps`. The physics moves bodies in steps of at most a sixtieth of a second (`Physics::MAX_DT`), so a tick at 60 ticks a second is one step, and at 30 it is two. `subSteps` is the number of smaller steps that each of them is split into, from `Physics::MIN_SUB_STEPS`, where a scene starts, to `PhysicsSettings::MAX_SUB_STEPS`. More of them hold heavier loads, and cost more.

## The character controller

The controller drives each `CharacterController` whose body is `Dynamic` and is simulated on this computer. It runs after the physics step, as it reads that step's contacts, so what a behavior sets in `onFixedUpdate`, such as `moveInput` or `jumpRequested`, moves the body from the next tick. Each tick, it does three things:

- It decides whether the character is `grounded`: whether it stands on something no steeper than `maxSlopeAngle`, or rests between two things that are steeper, as over a gap. There it stands as still as on the flat, as gravity pulls a walk only into its ground.
- It steers the body's velocity toward `moveInput`, by no more than `acceleration`. Only the level part of `moveInput` counts, on a slope as on the flat.
- It jumps, when a jump was asked for and the character is grounded and not prone.

It writes the velocity, **never the position**. The physics decides where the body goes, so a character cannot walk through a wall.

The character needs an enabled capsule collider. Without one it cannot climb a step, crouch or ride, and an error in the log names the first such character. Its body needs no settings of its own: a character never topples and never sleeps, whatever `freezeRotation` and `canSleep` say. To let one tumble, take the `CharacterController` off, or give it a [ragdoll](#ragdolls).

- **Ground**: steering follows the slope, up and down, at the level velocity of `moveInput`, so a ramp neither slows nor turns the character, nor does an edge low enough to walk over. Its feet do not slide: the ground's friction rubs only what is not steered, so a walk goes at the speed asked, and a loose deck or crate under it is not dragged along. The character stays grounded over a crest, down a slope, after a hard landing and down a drop within `stepHeight`, a stair's too. It falls off a taller one.
- **Jumps and throws**: while `jumping` is set, the character rises from a jump, a pad or a blast, and is not grounded until it stops rising. A pad or a blast throws it by adding to its `linearVelocity`, or with `push`: what that takes it off its ground with counts from 1 m/s, however fast it runs and whatever it runs into. Add to the speed and do not set it: the walk's own rise or sink, as on a stair, is taken off, so a speed that was set throws it too low or too high there. What another body does to it as they touch is no throw. A pad as narrow as a stair's step is a trigger, as who runs down a stair can pass over a solid step without touching it.
- **In the air**: `airborne` says that the character left the ground for good, by a throw or a fall farther than a step that it could climb (`stepHeight`), until it stands or holds on again. A lower drop, such as off a curb, is walked. As it comes down, a `LandingEvent` (`system/physics/physics_events.h`) says what it landed on and how fast the two came together, for a sound, a camera's dip or a fall's damage. Every end of a network game has both.
- **Walls**: a surface steeper than `maxSlopeAngle` is a wall. The part of `moveInput` that pushes into it is removed, so the character slides along the wall.
- **Steps**: the character climbs an edge up to `stepHeight`, if there is room above it and ground to walk on behind it. A taller edge is a wall. A stair whose risers are within `stepHeight` is walked up and down, up to 60 degrees. A steeper one is a ladder, which the game climbs with `climbing`. A climb of the whole `stepHeight` takes `stepClimbTime`, and less at a run ([how a climb goes](inside.md#the-character-controller)).
- **The view's glide**: an edge, a step and a landing move the feet at once, and a view that moved with them would jerk. So a view goes on where it was headed, as fast, and settles on the character, about as quickly as a climb of a full step (`stepClimbTime`). `glideAfter` is how far off it is, never more than `stepHeight`, and a `FollowCamera` stands off by that much. Only an end that simulates the character has a glide, so a view of another player's character follows its feet.
- **Coasting**: a shove's or a slide's speed is nobody's to steer, so the character coasts on it (`coastVelocity`). `moveInput` only turns it, as fast as steering turns in the air (`airControl`), and never slows it. The ground's friction slows it, and `coastDrag` slows it besides, in the air too. Once it is no faster than `moveInput`, steering takes the character again ([how a coast goes](inside.md#the-character-controller)).
- **Shoves**: with `canBeShoved` on, a speed nobody asked for, such as a blast's or a push's, starts a coast. It is off, as most games want: a player's character stays under its player's control, and steering takes a bump back at once. A push that goes on moves the character at the pusher's speed either way. What the ground does is no shove: riding ground that speeds up, or landing on a moving deck.
- **The moves a game chooses**: `canCrouch` is on, and `canGoProne`, `canSlide` and `canBeShoved` are off, until the game says otherwise. Asking for a move that is off does nothing.
- **Stance**: `wantedStance` asks for `Standing`, `Crouched` or `Prone`, and `stance` is how the character holds itself. Getting down is at once: the first capsule shortens to `crouchHeight` or `proneHeight`, and the feet stay where they are. Getting up waits for room: the character rises as far as a stance it can take with room above it, so from prone it rises to a crouch under a roof too low to stand under, and stays prone under one too low for a crouch.
- **The eye of a first-person character**: put a `CharacterEye` on a child of the character, placed where the eye is standing, and let the `FollowCamera` follow that child. In every stance the eye has the same share of the capsule's height, and it gets there smoothly, in about `easeTime` seconds. Its `drop` lowers it further while the game wants it, as in a slide. The child is where the eye is in the tick, so a shot leaves from its `worldPosition`, at the player's own computer and at the server alike.
- **Sliding**: `slideRequested` starts a slide on the ground while the character is crouched, and is cleared after each tick. The character coasts on the way it moves, at `slideSpeed` or faster if it already is. `sliding()` says it coasts crouched on its ground, with `canSlide` on, so a crouched shove slides too.
- **Riding**: a character on a moving body is carried at `groundVelocity`, the body's spin included, and steers relative to it. Turning the view along (`groundSpin`) is up to the game.
- **Climbing**: the game sets `climbing` and `climbNormal` on every tick in which the character holds a ladder or a ledge. The flag is cleared after each tick, so a character that is let go falls. While it holds on, gravity does not pull it, pushing into the face climbs at up to `climbSpeed`, and a jump leaps off.

`measuredSpeed` is the horizontal speed the controller gave the character, a coast's included, for choosing a walking clip. Every end of a network game has it: one that does not simulate the character takes it from the body's velocity and what carries it.

`walkVelocity` is the velocity of the walk relative to the ground, while the character stands on it or climbs a step and does not coast, and zero otherwise. The body's surface runs back at that speed (vkmPhysics' `surfaceVelocity`), and at the walk of any character it stands on as well, so its feet stay where they stand, and a character carries one that stands on its head. On a face it climbs or holds, and in a slide or a shove, the body rubs what it touches as any body does. In the air and at a wall it grips nothing, so it neither hangs between two walls nor is dragged into a corner.

`groundEntity` is what the character stands on while it is `grounded`, and null otherwise. It is the entity of that collider, so whatever the game puts on a ground is one lookup away, and on a terrain the layer painted there is too (`terrainLayerAt`, [terrain](../terrain.md#the-asset)). [Footsteps](../audio/using.md#footsteps) finds the ground's sound so. Every end of a network game has it. One that does not simulate the character has `grounded` from the server, and finds the ground below the feet, as far as `stepHeight`.

## Sleeping

A body at rest falls asleep together with everything it touches, and `Rigidbody::sleeping` says so. Falling asleep ends no contact.

Such a group wakes by itself when:

- a moving body touches it, dynamic or kinematic,
- your code gives one of its bodies a velocity,
- nothing holds it up any more,
- something it touches is destroyed, or no longer collides with it, even while something else still holds it: a post is taken from under a plank,
- a static body or a platform that touches it is new, is moved by your code, or gets another collider or friction,
- the ground under it changes: a terrain's heights, or a mesh or terrain collider that gets another mesh, scale or terrain,
- a joint of it is added, removed or changed, or the hook it hangs from moves,
- a surface against it starts to run, as a belt that is turned on,
- the scene's gravity changes.

A change your code makes to the sleeping body itself, such as to its mass, to its place by its `Transform`, or to the angle that a joint of it holds (`Joint::heldRotation`), may leave it asleep, and what lay on it too. Call `Rigidbody::wake` with the change, or move the body by `teleport`, which wakes it.

Turn `canSleep` off for a body whose contacts your code must hear of while it rests ([Events](#events)). A character never sleeps.

## Events

A behavior hears of its own entity's contacts through its hooks, such as `onCollisionEnter` and `onTriggerExit` ([scripting](../script/using.md#your-first-behavior)). Code that wants those of every body subscribes to `CollisionEvent` and `TriggerEvent` (`system/physics/physics_events.h`). Every pair that touches brings one in each tick, whose phase is **Began**, **Stayed** or **Ended**.

- While a sleeping body touches another sleeping or static one, no Stayed is sent.
- The events of a tick come in the same order on every computer.
- They are queued, so a listener runs after the tick and never while the bodies move ([events](../core/events.md)).
- A tick that a client runs again for the network sends no events a second time.
- A body that crosses a trigger or a dynamic body within one tick is noticed, however fast: Began comes in that tick and Ended in the next. It is the same when the trigger is what moves, so a blade that a behavior or a clip swings notices each body that it passes. When both turn fast, a brush with the edge can be missed. So can what a blade passes when it turns by more than some 45 degrees in one tick.
- The fast body pushes nothing that it crosses, and flies on: only static and kinematic bodies stop it. When it crosses several in one tick, each of them is reported, but not in the order of its way. When it ends the tick inside one, that hit is reported in the next tick, from where the two then lie. So this is for a thing that others are to hear of though it crosses them within one tick, such as a small ball that is thrown hard. A shot is a `cast` ([queries](#queries)): it stops at the first thing on its way and says where. With `hitTriggers` in its filter it meets triggers too.

To see the contacts, play in the editor and turn on **Contacts** under View > Show. After **Eject** they show without that.

## Queries

A query asks where things are and moves nothing. `raycast`, `spherecast` and `overlapSphere` (`system/physics/query.h`) read the scene itself, so they answer for where the bodies are now. A ray gives the nearest thing it hits, or nothing.

- A behavior calls its own `cast` and `overlapSphere`, which leave out its own entity, or in its place the one that the filter's `ignore` names. A behavior on a part of a character, such as a gun in its hand, names the character there.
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

**Letting a character fall** takes `get<Ragdoll>().active = true;`. The bones then stand for the character (`hasFallen`). Its own capsule stays where it was, but touches nothing and is found by no query, and its controller stops. With `active` false again it stands and walks from there, or from where `teleport` has put it. In a networked game the server sets it and every end is told ([`isAuthority`](../net/using.md#the-five-questions)).

**What it can carry.** A ragdoll that is let go falls and lies held together. One that hangs by a single bone, such as a hand on a ledge or the neck, may come apart. Some of its joints then carry from several to hundreds of times their body's weight, which is more than the physics promises to hold (vkmPhysics' `docs/how-it-works.md`, "The domain").

**The rig's scale** is built into the bones (`rigScale`). If you scale the rig afterwards, build the ragdoll again: every body would be in the wrong place. The engine logs it. Scaling a single bone in a clip is fine.

**Queries.** A query that ignores the character (`QueryFilter::ignore`) ignores its bones too, so a character that casts a ray from its own eye sees past them.
