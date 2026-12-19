# Inside physics

This page is for anyone who changes how the engine runs its physics. It follows one tick, from the scene to the library and back. Then it says how a moving body is drawn between two ticks, and why every computer gets the same result. Read it before you change the order of a tick or what it writes.

[Physics in a game](using.md) is what a game writes. What happens inside a step - pairs, contacts, the solver, sleep, fast bodies - belongs to the library and is told in `modules/vkmPhysics/docs/how-it-works.md`.

## The tick

`PhysicsSystem::fixedUpdate` hands vkmPhysics a copy of the world and writes the answer back. The library never sees a component.

1. **Gather.** Each body becomes a `Physics::Body` and each joint a `Physics::Joint`. Their ids are the slots of their entities. A body under a parent is handed over at its pose in the world.
2. **Leave out what cannot be stepped.** `Physics::unfit` says what that is: a NaN, a part smaller than the library takes, a body that fell off its world. Each is logged once.
3. **Step.** `Physics::Stepper::step` runs, and finds contacts on the engine's thread pool. The library takes no step longer than `Physics::MAX_DT`, so the engine runs a longer tick as the fewest equal steps that fit. A body that its caller moves is handed to each step at the place where that step leaves it. So every tick rate that a project may have works.
4. **Write back.** The system writes the velocities, which bodies sleep, what supports each body, and the poses that changed. Then it reports the contacts of the whole tick.

### What the engine decides

The library knows bodies and nothing else, so these rules are the system's:

- A bone of a ragdoll that a clip poses is handed over as `Kinematic` and touches nothing.
- Gravity does not pull a character that the game holds to a face (`CharacterController::climbing`).
- The character controller looks for steps, ground and headroom with spheres narrower than its capsule by how deep a body at rest may lie in what holds it. vkmPhysics keeps such a body out of its thinnest part's core, so that depth is `(1 - Physics::CORE_SIZE) * Physics::MIN_SIZE`, the same for a narrow character as for a wide one. The spheres then miss a wall that the capsule rests against. The same depth is how far below a step's top the feet count as up.
- The velocities of a kinematic body are measured from how its pose moved since the last tick.
- A body that another end of a network session decides is marked as not `simulated`. A tick that is run again writes no support for it.

### Ground made of triangles

The triangles of a mesh collider and the ground of a terrain are kept in the scene's `CollisionMeshes` (`src/engine/resource/collision_meshes.h`). All colliders on the same mesh or terrain share one set.

- **A mesh's triangles** are built off the frame when the mesh arrives or changes. The ticks wait while they are built (`ticksWait`).
- **A terrain's ground** is built between two ticks, so no tick waits for it. After that, only what the terrain's commits say has changed is written again (`Resource::changedSince`). So a tick always meets what the tick before it dug (`Engine::readyTick`). The cost is that of the area dug, or of the whole grid when a commit does not say where it changed.

### Waking what lies on moved ground

When the ground under a sleeping body moves, vkmPhysics leaves the body where it is: sunk into the ground, or over a gap. Waking it is up to the caller.

So each live tick compares every part made of ground, a mesh's triangles or a terrain's grid, with what the last live tick found. Where the two differ, it wakes each `Dynamic` body under which the ground may have moved (`PhysicsSystem::wakeOnMovedGround`). It does not matter who made the change: a brush in Play, its undo, the game's code, or a collider that got another mesh, scale or terrain, or was added or taken away.

How it finds those bodies depends on the change. Every build and every write of ground gets a number that no other has, and the ground keeps it.

- **A write to a terrain** numbers only the blocks of the grid it changed. A body wakes when its box lies over a block, in X and Z, with a later number than the last tick met (`Physics::HeightGrid::serialUnder`). Its height does not count, so a body on a ledge above the dug ground wakes too, and so does one in a cave below it.
- **Any other change** is a set that was built again, a part on other ground, or ground that is new or gone. A body wakes when its box meets the ground as it was or as it is. So a plank over a platform that was lowered or taken away wakes, even while something else still holds it.

This also says what does not wake:

- Paint, plants and layers move no height, so they wake nothing.
- A body that sleeps away from the blocks that changed sleeps on, and keeps its contacts.
- A part whose ground did not change looks at no body at all.
- A static body that moved, or a box or capsule that changed, is not ground and wakes nothing ([sleeping](using.md#sleeping)).

On a client, each tick remembers which bodies it woke, as far back as a replay reaches. A replay of the tick wakes the same ones. So a predicted body wakes on the tick on which it woke at the server. A body that the server moves is woken by its snapshots.

## Drawn between ticks

Bodies move on ticks, and frames come at their own rate. Drawn where its last tick left it, a body would jerk against a camera that moves in every frame. So `Engine::run` carries each moving body that this end simulates to where it is at the moment of the frame, before the frame's stages, and puts it back after them (`DrawnAhead`).

**A body that the step moves** goes where the tick's steps would take it if it touched nothing (vkmPhysics' `coasted`). It slows by its damping and turns about its center of mass. Gravity pulls it only if its last tick found nothing that held it, neither a contact nor a joint (`Rigidbody::held`). So a falling body is drawn where its steps will take it, and one at rest on a floor is not drawn sinking into it.

**A body that its caller moves**, because it is kinematic or is a bone that a clip poses, goes on at its velocity.

**A body under a parent**, such as a ragdoll's limb, is carried in the world, each parent before its children. The two kinds then differ, as their velocities do:

- The velocity of one that its caller moves is measured in the world and includes the parent's move. It is placed under the parent as this frame draws it.
- The velocity of one that the step moves is its own. It is placed under the parent as the last tick left it, so the parent's carry moves it too, as the next tick will.

**A body that leaves the world during a step** is parked for the rest of the tick: it stands still and touches nothing, and its joints stay (`PhysicsSystem::parkCarriedOut`). At the end of the tick it is written back where it left. The next tick leaves it out and logs it. Between ticks, it is drawn where that step leaves it.

**The cost.** The whole steps since a body's tick are computed once, and kept while the body starts from the same place. So a frame pays only for the last part of a step for each body.

**What is kept and what is not carried.**

- A pose that the frame itself wrote, by a teleport or a drag in the editor, is kept.
- A rig that a clip plays is posed for the moment of the frame as well. What a [socket](../animation/using.md#bone-sockets) holds is put back after the frame too, unless the frame took it off its bone.
- A body that another computer simulates is placed by its snapshots ([networking](../net/inside.md)).
- Nothing is carried while time stands still, or in a host that draws nothing.

## Determinism

The same world run twice ends the same to the bit, on any number of threads. Replay and the network rely on this.

- The step orders everything by a body's id, which is its entity's slot. Joints between the same two bodies are ordered by their own entity's slot. So the order in which the system gathers them decides nothing.
- vkmPhysics and the engine both forbid fused multiply-add ([building](../tools/building.md#compiler-flags)).
- A math library's sin, cos and the like can differ in the last bit between Linux and Windows. So a world is the same on both only where the game feeds the physics none of their results, as the stress project does.

## Key files

[Physics](../physics.md#where-the-code-is) names the folders and the headers to start with. Beside them: `src/engine/system/physics/drawn_ahead.h` (the bodies between ticks), `src/engine/core/frame/body_pose.h` (`worldPoseOf`), and `src/engine/ecs/component/physics/collider.h` (`physicsPartOf`, `colliderLocalBounds`, `buildColliderTriangles`). vkmPhysics' `README.md` is the map of the library.
