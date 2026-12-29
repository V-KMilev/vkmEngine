# Inside physics

This page is for anyone who changes how the engine runs its physics. It follows one tick, from the scene to the library and back. Then it says how a character climbs and coasts, how moving things are drawn between two ticks, and why every computer gets the same result. Read it before you change the order of a tick or what it writes.

[Physics in a game](using.md) is what a game writes. What happens inside a step - pairs, contacts, the solver, sleep, fast bodies - belongs to the library and is told in `modules/vkmPhysics/docs/how-it-works.md`.

## The tick

`PhysicsSystem::fixedUpdate` hands vkmPhysics a copy of the world and writes the answer back. The library never sees a component.

1. **Gather.** Each body becomes a `Physics::Body` and each joint a `Physics::Joint`. Their ids are the slots of their entities. A body under a parent is handed over at its pose in the world.
2. **Leave out what cannot be stepped.** `Physics::unfit` says what that is: a NaN, a part smaller than the library takes, a body that fell off its world. The log names the first body and the first joint, and no other while one is left out.
3. **Step.** `Physics::Stepper::step` runs, and finds contacts and solves its islands on the engine's thread pool. The pool hands out the islands one at a time, the largest first, so the last to finish is a small one. The library takes no step longer than `Physics::MAX_DT`, so the engine runs a longer tick as the fewest equal steps that fit. A body that its caller moves is handed to each step at the place where that step leaves it. So every tick rate that a project may have works.
4. **Write back.** The system writes the velocities, which bodies sleep, what supports each body, and the poses that changed. Then it reports the contacts of the whole tick.

### What the engine decides

The library knows bodies and nothing else, so these rules are the system's:

- A bone of a ragdoll that a clip poses is handed over as `Kinematic` and touches nothing.
- Gravity does not pull a character that the game holds to a face (`CharacterController::climbing`). One that walks on its ground it pulls only into that ground: the body's `acceleration` takes away all but the part along `groundNormal`. A coast and a climb up a step get all of it.
- The character controller looks for steps, ground and headroom with spheres narrower than its capsule by how deep a body at rest may lie in what holds it. vkmPhysics keeps such a body out of its thinnest part's core, so that depth is `(1 - Physics::CORE_SIZE) * Physics::MIN_SIZE`, the same for a narrow character as for a wide one. The spheres then miss a wall that the capsule rests against. The same depth is how far below a step's top the feet count as up.
- The velocities of a kinematic body are measured from how its pose moved since the last tick.
- A body that another end of a network session decides is marked as not `simulated`. A tick that is run again writes no support for it.

### Ground made of triangles

The triangles of a mesh collider and the ground of a terrain are kept in the scene's `CollisionMeshes` (`src/engine/resource/collision_meshes.h`). All colliders on the same mesh at the same scale share one set, and so do all on the same terrain.

- **A mesh's triangles** are built off the frame when the mesh arrives or changes. The ticks wait while they are built (`ticksWait`).
- **A terrain's ground** is built between two ticks, so no tick waits for it. After that, only what the terrain's commits say has changed is written again (`Resource::changedSince`). So a tick always meets what the tick before it dug (`Engine::readyTick`). The cost is that of the area dug, or of the whole grid when a commit does not say where it changed.

### Waking what lost its support

A body that slept on while what it lies on is dug away, raised or destroyed would hang in the air or stay sunk in the ground. vkmPhysics wakes it: each step compares what touched, what was jointed and the gravity with the last step (`modules/vkmPhysics/docs/how-it-works.md`, "Sleeping"). It does not matter who made the change: a brush in Play, its undo, the game's code, or a collider that got another mesh, scale or terrain, or was added or taken away.

- Paint, plants and layers move no height, so they wake nothing.
- All that a tick writes into a terrain's ground is one write, so a body that sleeps beside the changed squares sleeps on.

A replay does not take such a change back, so its steps find nothing to compare. Each live tick therefore remembers which bodies it woke, as far back as a replay reaches (`PhysicsSystem::noteWoken`), and on a client a replay of the tick wakes the same ones. So a predicted body wakes on the tick on which it woke at the server. A body that the server moves is woken by its snapshots.

## The character controller

What the character does is on [the page for games](using.md#the-character-controller). These are the rules behind its steps, its glide and its coast.

**How a climb goes.** The edge may be met square or aslant or along a wall beside it. A stair is climbed however narrow its treads, up to 60 degrees (measured with a capsule 0.3 m in radius and the default `stepHeight`): a tread need only be deep enough for the capsule to stand on its edge. The feet go up a step no slower than the walk would up the steepest slope it walks, and down one no slower than down such a stair, so a run down it never leaves it. Meanwhile only a push toward the edge goes on, enough to set the foot on it by the climb's end. So a slow walk or one nearly along the edge ends standing on top, not falling back, and up there the walk it came with comes back. The step carries the climb, so one that moves under it, a deck under way or a loose crate the walk shoves, is climbed as it goes, and the walk goes on relative to it. A further step is climbed on from there.

**When a climb ends early.** It ends when the character no longer goes toward the step, or when the step is no longer under it up there, as when it was shoved or driven off. It also ends at the first tick that took it no further. That is one that brought the feet no higher, as when a ceiling is in the way. Up there it is one that brought it no further onto the step, as when a wall leaves no room to stand.

**The view's glide.** The view takes a jump, a ceiling, a wall and a teleport with the body. The body, with all that the game reads, is where the tick put it.

**What is a throw.** The body's `tickVelocity` is the speed that the tick left it with. What it has more of as the next one begins, the game gave it, and what of that takes it off its ground faster than a contact bounces is a throw (`throwIfGiven`). What an edge or another body does to it within the step is none, or a run over a curb would be one. So whatever puts a speed in place, as a snapshot does, sets both. A throw in the middle of a climb takes over nothing of the climb's rise.

**The eye.** Each live tick moves a `CharacterEye` on toward its height, and a replay leaves it, as the ticks it runs again have moved it already. Nothing of it travels: each end works it out from the stance, which does. So a player's own end and the server have it alike in the same tick.

**How a coast goes.** The ground slows it by gravity times the geometric mean of the two bodies' friction. So on ground without friction it goes on, and a slope down speeds it. A wall takes the part going into it, and a step is climbed the way it goes. Off a drop it sails, where a walk steps down. Holding on to a face ends it at once. Standing up or a jump does not.

## Drawn between ticks

Bodies and animations move on ticks, and frames come at their own rate. Drawn where its last tick left it, a thing would jerk against a camera that moves in every frame. So `Engine::frame` carries each moving body, and what an `Animation` or a `CharacterEye` moves, to where it is at the moment of the frame. It does so for what this end simulates, before the frame's stages, and puts all of it back after them (`DrawnAhead`).

**A body that the step moves** goes where the tick's steps would take it if it touched nothing (vkmPhysics' `coasted`). It slows by its damping and turns about its center of mass. Gravity and its own `acceleration` pull it only if its last tick found nothing that held it, neither a contact nor a joint (`Rigidbody::held`). So a falling body is drawn where its steps will take it, and one at rest on a floor is not drawn sinking into it.

**A body that its caller moves**, because it is kinematic or is a bone that a clip poses, goes on at its velocity.

**A body under a parent**, such as a ragdoll's limb, is carried in the world, each parent before its children. The two kinds then differ, as their velocities do:

- The velocity of one that its caller moves is measured in the world and includes the parent's move. It is placed under the parent as this frame draws it. On a client, one below what the server moves is not carried: that parent stands where the frame falls already (`NetSession::isInterpolated`), and to add its move again would draw the part ahead of the rest.
- The velocity of one that the step moves is its own. It is placed under the parent as the last tick left it, so the parent's carry moves it too, as the next tick will.

**What an `Animation` moves** takes the pose that its keys have at that moment, its size too (`AnimationSystem::gatherDrawnPoses`). It takes it after the world pose of every body is read, and before the first body is carried. So a body below it moves with it once. A loop that jumps back is drawn at its end until the tick, as what it carries jumps on that tick too. A thing that something else has moved since its `Animation` did stays where that put it. A moving `Kinematic` body has only its size from the keys. Its place and its turn go on at its velocity, as those of what rides it do, so it can be drawn a little off its keys where they change speed.

**A body that leaves the world during a step** is parked for the rest of the tick: it stands still and touches nothing, and its joints stay (`PhysicsSystem::parkCarriedOut`). A joint whose anchor leaves the world first, while its body is still inside, is taken out for the rest of the tick. At the end of the tick the body is written back where it left. The next tick leaves both out and logs them. Between ticks, it is drawn where that step leaves it.

**The cost.** Each frame computes every step since a body's tick, and the part of the next one. At 60 ticks a second and more, a tick is one step, so a frame pays for that part alone. The bodies of one depth are carried side by side on the thread pool, each writing only its own pose, and the next depth waits for them. A playing `Animation` is read for the tick's moment and for the frame's, so it costs a frame more than it costs a tick.

**What is kept and what is not carried.**

- A pose that the frame itself wrote, by a teleport or a drag in the editor, is kept.
- A rig that a clip plays is posed for the moment of the frame as well. What a [socket](../animation/using.md#bone-sockets) holds is put back after the frame too, unless the frame took it off its bone.
- A body that another computer simulates is placed by its snapshots ([networking](../net/inside.md)).
- What a behavior moves on a tick, without a body, is drawn where that tick left it.
- Nothing is carried while time stands still, or in a host that draws nothing.

## Determinism

The same world run twice ends the same to the bit, on any number of threads. Replay and the network rely on this. `vkm_physics_hash` checks it on pools of several sizes, each in a process of its own ([testing](../tools/testing.md)).

- The step orders everything by a body's id, which is its entity's slot. Joints between the same two bodies are ordered by their own entity's slot. So the order in which the system gathers them decides nothing.
- vkmPhysics and the engine both forbid fused multiply-add ([building](../tools/building.md#compiler-flags)).
- A math library's sin, cos and the like can differ in the last bit between Linux and Windows. So a world is the same on both only where the game feeds the physics none of their results, as the stress project does.

## Key files

[Physics](../physics.md#where-the-code-is) names the folders and the headers to start with. Beside them: `src/engine/system/physics/drawn_ahead.h` (moving things between ticks), `src/engine/core/frame/body_pose.h` (`worldPoseOf`), and `src/engine/ecs/component/physics/collider.h` (`physicsPartOf`, `colliderLocalBounds`, `buildColliderTriangles`). vkmPhysics' `README.md` is the map of the library.
