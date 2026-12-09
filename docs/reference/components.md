# Components

Every component that a scene file keeps, with the fields you can author and what each is for. Look here for a field's name, its range or its default. The part's own page says how to use it.

Made from the code by `tests/docs/reference.py`. Do not edit this page: change the code it reads, then run the script again.

## Animation

### Animation

An animation that moves, turns and scales its entity. `src/engine/ecs/component/animation/animation.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `position` | `AnimationTrack<glm::vec3>` |  |  | Keys where its Transform stands |
| `rotation` | `AnimationTrack<glm::quat>` |  |  | Keys how its Transform turns |
| `scale` | `AnimationTrack<glm::vec3>` |  |  | Keys its Transform's size |
| `length` | `float` | `0` | 0 to 100000 | Seconds it runs at least; 0 runs to its last key |
| `speed` | `float` | `1` | 0 to MAX_PLAY_SPEED | Multiplies the simulation's time |
| `looping` | `bool` | `true` |  | Wraps at its end rather than stopping |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |

### AnimationTrack

Keyframes of type T in order of time, with an easing curve between them. It is a value that a component above holds. `src/engine/ecs/component/animation/animation.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `easing` | `Easing` | `Easing::Linear` | linear, easeInQuad, easeOutQuad, easeInOutQuad, easeInCubic, easeOutCubic, easeInOutCubic, easeInQuart, easeOutQuart, easeInOutQuart, easeInQuint, easeOutQuint, easeInOutQuint, easeInSine, easeOutSine, easeInOutSine, easeInExpo, easeOutExpo, easeInOutExpo, easeInCirc, easeOutCirc, easeInOutCirc, easeInBack, easeOutBack, easeInOutBack, easeInElastic, easeOutElastic, easeInOutElastic, easeInBounce, easeOutBounce, easeInOutBounce | The curve each segment between two keys eases through |
| `keyframes` | `std::vector<Keyframe<T>>` |  |  | Its keys, in time order; two at one time keep the order they were added in |

### Keyframe

One key of a track: the value at a time. It is a value that a component above holds. `src/engine/ecs/component/animation/animation.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `t` | `float` | `0` |  | Its time, in the unit the track is read at: mostly seconds |
| `v` | `T` | `{}` |  | The value at that time |

### Animator

Plays clips on a rig: it holds the skeleton, the clip and the position in the clip. `src/engine/ecs/component/animation/animator.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `skeleton` | `AssetRef<SkeletonAsset>` |  |  | The rig it poses; none poses nothing |
| `clip` | `AssetRef<AnimationClipAsset>` |  |  | The clip playing on it; none holds the bind pose |
| `speedClips` | `std::vector<SpeedClip>` |  |  | Clips played by how fast the character goes, slowest first: idle, walk, run |
| `speed` | `float` | `1` | -MAX_PLAY_SPEED to MAX_PLAY_SPEED | Multiplies the simulation's time |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |
| `looping` | `bool` | `true` |  | Wraps at the clip's end rather than stopping |

### SpeedClip

A clip that an Animator plays from a given speed up, until the next clip's. It is a value that a component above holds. `src/engine/ecs/component/animation/animator.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `clip` | `AssetRef<AnimationClipAsset>` |  |  |  |
| `fromSpeed` | `float` | `0` | 0 to 100 | Played from this speed up, until the next clip's |

### BoneSocket

Makes an entity follow one bone of a rig, such as a weapon in a hand. `src/engine/ecs/component/animation/bone_socket.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `bone` | `std::string` |  |  | The bone of the rig above that it follows, by name; none places nothing |
| `offset` | `Transform` |  |  | Where it sits on that bone |

## Audio

### AudioListener

The ear of the scene: spatial sounds are heard from where its entity is and how it is turned. `src/engine/ecs/component/audio/audio_listener.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `active` | `bool` | `true` |  | One listener is heard: of several, the lowest-numbered entity |
| `volume` | `float` | `1` | 0 to 1 | Gain for everything it hears, under the player's volume |

### AudioSource

Plays one sound at a time, in the world or without a place. `src/engine/ecs/component/audio/audio_source.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `clip` | `AssetRef<AudioClipAsset>` |  |  | The sound it plays |
| `volume` | `float` | `1` | 0 to 2 | Gain, multiplied into the listener's |
| `pitch` | `float` | `1` | 0.1 to 4 | Playback rate; it shifts the pitch too |
| `loop` | `bool` | `false` |  | Starts over at the end |
| `spatial` | `bool` | `true` |  | Placed in the world, fading with distance; off for music and UI |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |
| `minDistance` | `float` | `Audio::VoiceParams{}.minDistance` | 0 to 1000 | Full volume inside this radius: the emitter's size |
| `maxDistance` | `float` | `Audio::VoiceParams{}.maxDistance` | 0 to 5000 | Silent at this radius |
| `rolloff` | `Audio::Rolloff` | `Audio::Rolloff::Linear` | Linear, Inverse | Between the two: Linear straight, Inverse steep near the source |
| `acoustics` | `bool` | `true` |  | Shaped by the colliders: muffled behind a wall, ringing in a room; off to cut through |
| `priority` | `int` | `0` | -100 to 100 | When too many play, the lower priority gives way |

## Effect

### Decal

A picture projected onto the surfaces around it, such as a bullet hole or a scorch mark. `src/engine/ecs/component/effect/decal.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `material` | `AssetRef<MaterialAsset>` |  |  | Its albedo, with alpha, is what lands on the surface |
| `color` | `glm::vec3` | `glm::vec3(1)` |  | Multiplies the material's albedo, so one material serves every color |
| `angleFade` | `float` | `0.5` | 0 to 1 | How wide the fade is as the surface turns away from the projector; 0 is a hard cut |
| `opacity` | `float` | `1` | 0 to 1 | How much of the material lands |

### ParticleEmitter

Gives off particles that the CPU simulates: fire, smoke, sparks, impacts, trails, heat haze. `src/engine/ecs/component/effect/particle_emitter.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `emitting` | `bool` | `true` |  |  |
| `rate` | `float` | `30` | 0 to 5000 | Particles a second |
| `ratePerMeter` | `float` | `0` | 0 to 1000 | Particles a meter it travels, besides the rate: a trail behind a mover |
| `maxParticles` | `uint32_t` | `256` | 1 to 50000 | Most alive at once |
| `burst` | `uint32_t` | `0` | 0 to 50000 | Spawned at once on the next update, besides the rates; set again to fire again |
| `destroyWhenSpent` | `bool` | `false` |  | Once spent, the entity and everything under it go |
| `shape` | `EmitShape` | `EmitShape::Cone` | Point, Sphere, Hemisphere, Cone, Box, Disc | Where particles are born, and which way they leave, in its own frame |
| `radius` | `float` | `0` | 0 to 100 | The shape's radius |
| `angle` | `float` | `glm::radians(25)` | 0 to 3.1416 | The widest off +Y one leaves; 0 sends each straight up |
| `halfExtents` | `glm::vec3` | `{0.5}` | 0 to 100 | The box's half sizes |
| `fromSurface` | `bool` | `false` |  | Born on the shape's surface or rim, not inside it |
| `lifetime` | `FloatRange` | `{1.5, 1.5}` | 0.01 to 60 | How long each lives, picked between the two |
| `speed` | `FloatRange` | `{2, 2}` | 0 to 200 | How fast each leaves, picked between the two |
| `inheritVelocity` | `float` | `0` | 0 to 1 | The share of the emitter's own velocity it is born with |
| `acceleration` | `glm::vec3` | `{0, -2, 0}` | -100 to 100 | A world-space push on each, as gravity |
| `drag` | `float` | `0` | 0 to 50 | It keeps exp(-drag) of its velocity a second |
| `turbulence` | `float` | `0` | 0 to 200 | How hard the swirls push |
| `turbulenceScale` | `float` | `1` | 0.01 to 100 | How far the swirls span |
| `size` | `FloatRange` | `{0.25, 0.25}` | 0 to 50 | Half a card's width at birth, picked between the two |
| `sizeOverLife` | `Curve` | `{{{ } { }}}` | 0 to 10 | Multiplies the size it was born with |
| `color` | `Gradient` | `{{{ { }} { { }}}}` |  | Its color over its life; alpha fades it |
| `intensity` | `float` | `1` | 0 to 1000 | Multiplies the color; past 1, what it gives off blooms |
| `rotation` | `FloatRange` | `{0, 0}` | -6.2832 to 6.2832 | How far each is turned at birth, about the view |
| `spin` | `FloatRange` | `{0, 0}` | -62.832 to 62.832 | How fast each turns |
| `softness` | `float` | `1` | 0 to 1 | The disc's edge: 1 soft, 0 hard; unread with a texture |
| `blend` | `ParticleBlend` | `ParticleBlend::Additive` | Additive, Alpha, Distortion | Additive for fire, Alpha for lit smoke, Distortion for heat haze |
| `emission` | `float` | `0` | 0 to 1 | The share of its color an Alpha one gives off: fire in smoke |
| `distortion` | `float` | `0.03` | 0 to 0.5 | How far a Distortion one bends the view, in view heights |
| `lightIntensity` | `float` | `0` | 0 to 10000 | Light each live particle gives off; 0 none, no shadow |
| `lightColor` | `glm::vec3` | `{1, 0.6, 0.3}` |  | The color of the light its particles give off |
| `lightRadius` | `float` | `8` | 0.1 to 200 | How far the light reaches |
| `render` | `ParticleRender` | `ParticleRender::Billboard` | Billboard, Stretched, Trail | A card facing the view, stretched along its travel, or a trail |
| `stretch` | `float` | `0.05` | 0 to 2 | Seconds of its travel it spans |
| `trailLength` | `float` | `0.3` | 0.01 to 10 | Seconds it trails |
| `texture` | `AssetRef<TextureAsset>` |  |  | What each particle shows, tinted by its color; none draws a soft disc |
| `normalMap` | `AssetRef<TextureAsset>` |  |  | An Alpha one's normal map, frame for frame: each puff lit by its own folds, not as a ball |
| `sheetColumns` | `uint32_t` | `1` | 1 to PARTICLE_SHEET_SIDE_MAX | The texture as a sheet of frames, read left to right from the top |
| `sheetRows` | `uint32_t` | `1` | 1 to PARTICLE_SHEET_SIDE_MAX | The texture as a sheet of frames, read left to right from the top |
| `sheetFps` | `float` | `0` | 0 to 120 | Frames a second, looping; 0 plays the sheet once a life |
| `randomFrame` | `bool` | `false` |  | Each particle starts on a frame of its own |
| `sheetBlend` | `bool` | `false` |  | Each frame fades into the next: a slow flipbook moves smoothly |
| `collide` | `bool` | `false` |  | Strikes the physics world's bodies, a ray each step |
| `bounce` | `float` | `0.3` | 0 to 1 | The share of its speed into a surface it keeps |
| `lifeLostOnHit` | `float` | `0` | 0 to 1 | The share of its whole life a strike takes; 1 ends it |
| `seenBy` | `SeenBy` | `SeenBy::All` | All, AllButEye, EyeOnly, Viewmodel | Who draws its particles, as for a Mesh |

## Landscape

### Terrain

Puts a terrain asset in the world, centered on the entity. `src/engine/ecs/component/landscape/terrain.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `terrain` | `AssetRef<TerrainAsset>` |  |  |  |
| `castShadows` | `bool` | `true` |  | Whether its ground casts shadows, and its plants where their layer does |

### Water

Makes the surface of an entity's Mesh water, which bodies float on. `src/engine/ecs/component/landscape/water.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `waves` | `float` | `0` | 0 to 1 | Share of the scene's waves moving it: 0 a pond, 1 the sea |
| `ripples` | `float` | `0.5` | 0 to 1 | Share of the scene's ripples it shows: 1 open water |
| `flow` | `float` | `0` | -20 to 20 | How fast it runs along the mesh's +U: a river's strip |
| `depth` | `float` | `10` | 0 to 1000 | How far below its surface it reaches; 0 has no bottom |
| `foam` | `float` | `0` | 0 to 1 | How readily its squeezed crests whiten: 0 never |
| `waterline` | `float` | `0` | 0 to Water::MOST_WATERLINE | Foam where it meets what stands in it; 0 none |

## Light

### IrradianceVolume

Indirect light for the inside of a box, from a grid of probes. `src/engine/ecs/component/light/irradiance_volume.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `halfExtents` | `glm::vec3` | `glm::vec3(10, 5, 10)` | 0.1 to 1000 | Half its box, in meters |
| `resolutionX` | `uint32_t` | `8` | 1 to IrradianceVolume::MAX_RESOLUTION | Probes along X |
| `resolutionY` | `uint32_t` | `4` | 1 to IrradianceVolume::MAX_RESOLUTION | Probes along Y |
| `resolutionZ` | `uint32_t` | `8` | 1 to IrradianceVolume::MAX_RESOLUTION | Probes along Z |
| `intensity` | `float` | `1` | 0 to 8 | Scales its baked light |
| `blendDistance` | `float` | `1` | 0 to 50 | How far inside the box its light fades in; 0 is a hard edge |

### Light

A light in the scene, placed and turned by the entity's Transform. `src/engine/ecs/component/light/light.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `type` | `LightType` | `LightType::Directional` | Directional, Point, Spot | A sun, a point lamp or a spot |
| `color` | `glm::vec3` | `{1, 1, 1}` |  |  |
| `intensity` | `float` | `1` | 0 to 100000 | How bright: a sun takes hundreds, a room's lamp tens |
| `radius` | `float` | `10` | 0.1 to 1000 | How far a lamp or a spot reaches |
| `innerConeAngle` | `float` | `0.5` | 0 to 1.5708 | A spot's cone at full brightness |
| `outerConeAngle` | `float` | `0.785` | 0 to 1.5708 | A spot's cone where its light ends |
| `shadows` | `LightShadows` | `LightShadows::Live` | None, Live, Baked | Live, drawn each frame; Baked, for one that never moves: fixed meshes' shadows in it are baked |
| `shadowDistance` | `float` | `100` | 1 to 1000 | How far from the camera a sun's shadows reach |
| `shadowPriority` | `int` | `0` | -100 to 100 | When the atlas is full, the highest keep their shadows, then the nearest |
| `sourceRadius` | `float` | `glm::radians(0.5)` | 0 to 2 | Its source's size: the larger, the softer; the sun is 0.27 deg |
| `flicker` | `float` | `0` | 0 to 1 | How deep it wavers, as a fire does: 0 steady, 1 to dark |
| `inCaptures` | `bool` | `true` |  | Off for one that never holds still, or nearby probes never settle |

### ReflectionProbe

Reflections and indirect light for the inside of a box, such as a room. `src/engine/ecs/component/light/reflection_probe.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `halfExtents` | `glm::vec3` | `glm::vec3(5)` | 0.1 to 1000 | Half its box, which should match the room's walls |
| `falloff` | `float` | `0.2` | 0 to 1 | The share of the box over which it fades to the sky |

## Net

### NetLocal

Keeps an entity and everything below it off the network, so that each end runs its own copy. `src/engine/ecs/component/net/net_local.h`.

It has no fields to author.

### NetSpawn

Tells clients which prefab the server built at this entity after the scene loaded. It is a value that a component above holds. `src/engine/ecs/component/net/net_spawn.h`.

It has no fields to author.

## Physics

### Buoyancy

Makes a dynamic Rigidbody float on the water it is in. `src/engine/ecs/component/physics/buoyancy.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `buoyancy` | `float` | `2.2` | 0 to 20 | Lift wholly under, in gravities: above 1 it floats |
| `drag` | `float` | `1.6` | 0 to 50 | How fast its speed through the water decays, wholly under |
| `righting` | `float` | `6` | 0 to 100 | How fast it turns to lie along the surface |

### CharacterController

Moves a character: it turns a wanted direction into velocity on a Rigidbody, and reports what the character stands on. `src/engine/ecs/component/physics/character_controller.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `jumpSpeed` | `float` | `5` | 0 to 100 | Upward speed a jump starts at |
| `acceleration` | `float` | `40` | 0 to 1000 | How fast its velocity closes on the direction asked for |
| `airControl` | `float` | `0.25` | 0 to 1 | The share of that acceleration it has in the air |
| `maxSlopeAngle` | `float` | `50` | 0 to 90 | Steeper than this, in degrees, holds nothing up: it slides |
| `knockbackDrag` | `float` | `0` | 0 to 1000 | How fast a shove's speed bleeds off; 0 leaves it to steering |
| `stepHeight` | `float` | `0.4` | 0 to 10 | Tallest thing it climbs instead of stopping; 0 makes a curb a wall |
| `stepClimbTime` | `float` | `0.12` | 0 to 10 | Seconds a climb of the full step height takes; 0 climbs in one tick |
| `climbSpeed` | `float` | `3` | 0 to 100 | Up or down a face while gameplay holds it to one |
| `crouchHeight` | `float` | `1` | 0.1 to 10 | The capsule's whole height crouched, caps included; its feet stay put |

### Collider

The shape that an entity collides as, made of one part or more in the frame of its Transform. `src/engine/ecs/component/physics/collider.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `isTrigger` | `bool` | `false` |  | Reports overlaps as events and is never pushed |
| `enabled` | `bool` | `true` |  | Off: inert, with no contacts and no debug drawing; for pooled objects |
| `parts` | `std::vector<ColliderPart>` | `{ ColliderPart{} }` |  | One or more parts in the entity's frame; a unit box by default |

### ColliderPart

One shape of a collider, in the entity's local frame. It is a value that a component above holds. `src/engine/ecs/component/physics/collider.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `shape` | `ColliderShape` | `ColliderShape::Box` | Box, Capsule, Mesh, Terrain | Which of its fields it reads: a box's, a capsule's or a mesh's |
| `center` | `glm::vec3` | `{0, 0, 0}` |  | Offset from the entity's origin |
| `halfExtents` | `glm::vec3` | `{0.5, 0.5, 0.5}` | Physics::MIN_SIZE to Physics::MAX_EXTENT | A box's half sizes |
| `radius` | `float` | `0.5` | Physics::MIN_SIZE to Physics::MAX_EXTENT | A capsule's radius |
| `halfHeight` | `float` | `0.5` | 0 to Physics::MAX_EXTENT | Half a capsule's segment, caps excluded: 0 is a sphere |
| `mesh` | `AssetRef<MeshAsset>` | `{}` |  | The mesh whose triangles it is |
| `meshScale` | `glm::vec3` | `{1, 1, 1}` | MIN_MESH_SCALE to 1000 | Scales every vertex, as the Transform's scale does not |

### Joint

Ties this entity's body to another one, at a point on each. `src/engine/ecs/component/physics/joint.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `type` | `Physics::JointType` | `Physics::JointType::Point` | Point, Distance | Point holds the anchors together, Distance a length apart |
| `connected` | `EntityId` | `{}` |  | The body it is tied to; none, or itself, turns it off |
| `anchor` | `glm::vec3` | `{0, 0, 0}` |  | On this body, in its frame |
| `connectedAnchor` | `glm::vec3` | `{0, 0, 0}` |  | On the other body, in its frame |
| `distance` | `float` | `-1` | -1 to 1000 | Held apart by this; negative takes it from the first tick |
| `stiffness` | `float` | `1` | 0 to 1 | How hard drifted anchors are pulled back, 0 to 1: at 0 drift is left |
| `holdTorque` | `float` | `0` | 0 to 10000 | Most torque spent holding their angle; 0 leaves it free |
| `holdHertz` | `float` | `Physics::Joint{}.holdHertz` |  | How fast that torque brings the angle back, in hertz, above zero: a stiffer hold sags less under a load |
| `collideConnected` | `bool` | `false` |  | Whether the two still collide: off, as jointed bodies overlap at the joint and would fight |

### Ragdoll

Lets the physics move a rig, or the animation. `src/engine/ecs/component/physics/ragdoll.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `active` | `bool` | `false` |  | On, physics poses the rig; off, the bodies follow the animation |
| `root` | `EntityId` | `{}` |  | The node its bones' bodies are grouped under |
| `rigScale` | `float` | `1` |  | The rig's world scale when its bones were built |
| `bones` | `std::vector<RagdollBone>` |  |  | One per simulated bone |

### RagdollBone

One bone of a ragdoll, and the body that stands for it. It is a value that a component above holds. `src/engine/ecs/component/physics/ragdoll.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `bone` | `int32_t` | `-1` |  | The rig's bone it is, by index |
| `body` | `EntityId` | `{}` |  | The entity simulating it |
| `bodyFromBone` | `glm::mat4` | `glm::mat4(1)` |  | The bone as its body sees it: bone space to body space |

### Rigidbody

Makes an entity a body that the physics moves: how it moves, its material and its mass. `src/engine/ecs/component/physics/rigidbody.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `linearVelocity` | `glm::vec3` | `{0, 0, 0}` |  | World velocity of its origin; a Kinematic body's is measured from how it moved |
| `angularVelocity` | `glm::vec3` | `{0, 0, 0}` |  | World spin about its origin: its axis times its speed |
| `motion` | `Physics::Motion` | `Physics::Motion::Dynamic` | Dynamic, Kinematic, Static | Dynamic falls and is pushed, Kinematic is moved, Static never moves |
| `mass` | `float` | `1` | 0.01 to 1000 | Kilograms, while Dynamic |
| `linearDamping` | `float` | `0.01` | 0 to 1 | Speed it bleeds a second |
| `angularDamping` | `float` | `0.05` | 0 to 1 | Spin it bleeds a second |
| `restitution` | `float` | `0.2` | 0 to 1 | Bounciness |
| `friction` | `float` | `0.5` | 0 to 2 | How it grips what it slides on |
| `gravityScale` | `float` | `1` | 0 to 2 | Multiplies the world's gravity: 0 floats; a pull past vkmPhysics' MAX_ACCELERATION leaves it out |
| `layer` | `int` | `1` |  | The layer it is on, one bit; None collides with nothing |
| `collidesWith` | `int` | `~0` |  | A pair collides only if each is in the other's layers |
| `freezeRotation` | `bool` | `false` |  | Contacts never turn it: for a character |
| `canSleep` | `bool` | `true` |  | Off for one a script drives that must answer at rest |

## Render

### Camera

A camera: how it projects, and whether the game may look through it. `src/engine/ecs/component/render/camera.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `projection` | `ProjectionType` | `ProjectionType::Perspective` | Perspective, Orthographic |  |
| `fovY` | `float` | `glm::radians(70)` | 0.1745 to 2.967 | The vertical field of view |
| `orthoHeight` | `float` | `10` | 0.1 to 1000 | Half the view's height, in meters |
| `aspect` | `float` | `0` | 0 to 10 | Width over height; 0 follows the viewport |
| `zNear` | `float` | `0.1` | 0.001 to Camera::MAX_FAR | Nearer than this is not drawn |
| `zFar` | `float` | `1000` | 0.01 to Camera::MAX_FAR | Farther than this is not drawn |
| `active` | `bool` | `true` |  | Whether the game may draw through it |
| `viewmodelFovY` | `float` | `0` | 0 to 2.967 | The FOV arms and a weapon draw at; 0 is the camera's |

### FollowCamera

Makes a camera follow an entity from behind, moving closer when a wall is in the way. `src/engine/ecs/component/render/follow_camera.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `target` | `EntityId` |  |  | The entity it follows; none leaves it where it is |
| `distance` | `float` | `4.5` | 0 to 100 | How far behind it sits with nothing in the way |
| `height` | `float` | `1` | -10 to 10 | How high over the target's origin it orbits |
| `lookAction` | `std::string` |  |  | An action held to orbit it with the pointer, such as Look |
| `sensitivity` | `float` | `0.0035` | 0 to 0.1 | Radians it turns a pixel the pointer moves |
| `minPitch` | `float` | `glm::radians(-70)` | -1.5533 to 1.5533 | The lowest it looks |
| `maxPitch` | `float` | `glm::radians(60)` | -1.5533 to 1.5533 | The highest it looks |

### LOD

Coarser meshes that take the place of the entity's Mesh as it gets farther away. `src/engine/ecs/component/render/lod.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `levels` | `std::vector<LODLevel>` |  |  | Near to far; the Mesh draws before them all |
| `bias` | `float` | `1` | 0.1 to 4 | Scales every level's range: above 1 keeps detail further out |

### LODLevel

A coarser mesh, drawn from a given distance on. It is a value that a component above holds. `src/engine/ecs/component/render/lod.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `mesh` | `AssetRef<MeshAsset>` |  |  | The mesh it draws; none draws the Mesh's own |
| `fromDistance` | `float` | `0` | 0 to 100000 | Drawn from this far out at a 60-degree field of view, until the next level's |

### Mesh

Draws a mesh with a material at the entity. `src/engine/ecs/component/render/mesh.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `mesh` | `AssetRef<MeshAsset>` |  |  |  |
| `material` | `AssetRef<MaterialAsset>` |  |  |  |
| `castShadows` | `bool` | `true` |  |  |
| `seenBy` | `SeenBy` | `SeenBy::All` | All, AllButEye, EyeOnly, Viewmodel | Who draws it through a scene camera; the editor's view draws all |
| `movable` | `bool` | `true` |  | Off for scenery that never moves: the renderer keeps its work |

### Outline

Draws a line of one color around the Mesh on this entity. `src/engine/ecs/component/render/outline.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `color` | `glm::vec3` | `{1, 0.55, 0.1}` |  | Shown as the tonemap shows it, however bright the scene |
| `width` | `float` | `2` | 0 to 8 | Pixels of the window |
| `throughWalls` | `bool` | `false` |  | Drawn where something stands in front of the mesh too |
| `enabled` | `bool` | `true` |  | Off costs nothing |

## Scene

### Hidden

Hides an entity and everything below it: nothing there is drawn, gives light, makes a sound or takes the pointer. `src/engine/ecs/component/scene/hidden.h`.

It has no fields to author.

### Name

A name for people to read. `src/engine/ecs/component/scene/name.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `value` | `char[64]` | `{}` |  | UTF-8, null-terminated: 63 bytes at most |

### Transform

Where an entity is, how it is turned and how large it is, relative to its parent, or to the world when it has none. `src/engine/ecs/component/scene/transform.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `position` | `glm::vec3` | `{0, 0, 0}` |  |  |
| `rotation` | `glm::quat` | `{1, 0, 0, 0}` |  |  |
| `scale` | `glm::vec3` | `{1, 1, 1}` |  |  |

## UI

### UIButton

A button, drawn over the rectangle of its element. `src/engine/ecs/component/ui/ui_button.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `normalColor` | `glm::vec4` | `{0.18, 0.2, 0.26, 0.95}` |  |  |
| `hoverColor` | `glm::vec4` | `{0.26, 0.3, 0.4, 0.95}` |  |  |
| `pressedColor` | `glm::vec4` | `{0.12, 0.14, 0.18, 0.95}` |  |  |
| `disabledColor` | `glm::vec4` | `{0.15, 0.15, 0.17, 0.6}` |  |  |
| `shape` | `UIShape` |  |  | Corners, edge and fade, whatever state colors it |
| `interactable` | `bool` | `true` |  | Off it takes no clicks and draws in Disabled Color |

### UIShape

How a filled rectangle looks besides its color: its corners, its border and a gradient. It is a value that a component above holds. `src/engine/ecs/component/ui/ui_shape.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `cornerRadius` | `float` | `0` | 0 to 4096 | Corner rounding in reference pixels |
| `borderWidth` | `float` | `0` | 0 to 512 | An edge drawn inside the rect; 0 is none |
| `borderColor` | `glm::vec4` | `{1, 1, 1, 1}` |  |  |
| `gradient` | `bool` | `false` |  | Fades the fill to Bottom Color at the bottom edge |
| `bottomColor` | `glm::vec4` | `{1, 1, 1, 1}` |  | The fill at the bottom edge, while Gradient is on |

### UICanvas

The root of one layer of UI on the screen. `src/engine/ecs/component/ui/ui_canvas.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `referenceHeight` | `float` | `REFERENCE_HEIGHT` | 1 to 8192 | The height it is laid out at, scaled to the view's |
| `sortOrder` | `int32_t` | `0` | -1000 to 1000 | Higher draws on top across canvases |
| `pausesGame` | `bool` | `false` |  | While it shows, the world stands still, the cursor is free and the canvases under it hide |
| `toggleAction` | `std::string` |  |  | An action whose press shows or hides it, such as Menu |

### UIChoice

Lets the player choose one of several options with two UIButtons. `src/engine/ecs/component/ui/ui_choice.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `options` | `std::vector<std::string>` |  |  | What its text shows, one a line, in step order |
| `index` | `int` | `0` |  | Stepped by the arrows; write it to set it; out of range shows nothing |
| `back` | `EntityId` | `{}` |  | The UI Button stepping toward the first option |
| `next` | `EntityId` | `{}` |  | The UI Button stepping toward the last |
| `text` | `EntityId` | `{}` |  | Its UI Text shows the option: best a child; none for no text |

### UIElement

The rectangle of a part of the UI. `src/engine/ecs/component/ui/ui_element.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `anchor` | `glm::vec2` | `{0.5, 0.5}` | 0 to 1 | The parent's point it hangs from, 0 to 1 from the top left |
| `pivot` | `glm::vec2` | `{0.5, 0.5}` | 0 to 1 | Its own point placed at the anchor |
| `position` | `glm::vec2` | `{0, 0}` |  | Offset from the anchor, in reference pixels |
| `size` | `glm::vec2` | `{100, 100}` | -8192 to 8192 | Reference pixels, added to Relative Size's share |
| `relativeSize` | `glm::vec2` | `{0, 0}` | 0 to 1 | Its share of the parent's size, added to Size |
| `opacity` | `float` | `1` | 0 to 1 | How opaque it and its subtree draw; at 0 it takes no clicks |
| `blocksPointer` | `bool` | `true` |  | Stops a click reaching what is behind it |
| `clipChildren` | `bool` | `false` |  | Bounds what is under it, drawn and clicked, to its rect |

### UIImage

Fills the rectangle of its element with a color, or with a texture multiplied by it. `src/engine/ecs/component/ui/ui_image.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `color` | `glm::vec4` | `{1, 1, 1, 1}` |  | The tint, or the fill with no texture |
| `shape` | `UIShape` |  |  | Corners, edge and fade; flat at its defaults |
| `texture` | `AssetRef<TextureAsset>` |  |  | The picture stretched over it; none fills with the color |

### UIScroll

Lets the content of an element scroll inside it, and cuts off what lies outside. `src/engine/ecs/component/ui/ui_scroll.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `offset` | `glm::vec2` | `{0, 0}` |  | How far the content has scrolled, in reference pixels |
| `wheelStep` | `float` | `60` | 1 to 500 | Reference pixels a wheel notch moves it |

### UISlider

Lets the player set a value by dragging along a UIButton, which is the track. `src/engine/ecs/component/ui/ui_slider.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `value` | `float` | `0` |  | Set by a drag, within its range; write it to set the slider |
| `minValue` | `float` | `0` |  | The value at the track's left end |
| `maxValue` | `float` | `1` |  | The value at its right end |
| `step` | `float` | `0` |  | What a drag snaps to, from Min Value; 0 is continuous |
| `fill` | `EntityId` | `{}` |  | Grown to the value: best the track's child; none for no fill |
| `knob` | `EntityId` | `{}` |  | Stood at the value: best the track's child; none for no knob |

### UIStack

Places the children of an element one after another, in the order of the siblings. `src/engine/ecs/component/ui/ui_stack.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `axis` | `Axis` | `Axis::Vertical` | Vertical, Horizontal | Vertical lays the children top to bottom, Horizontal left to right |
| `spacing` | `float` | `0` | 0 to 1000 | Reference pixels between one child and the next |

### UIText

Text in the rectangle of its element, on one line or more. `src/engine/ecs/component/ui/ui_text.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `text` | `std::string` |  |  | UTF-8; what the font does not cover draws nothing |
| `font` | `std::string` |  |  | The font file it is drawn in; none is the engine's |
| `pixelSize` | `float` | `32` | 1 to 512 | Text height in reference pixels |
| `color` | `glm::vec4` | `{1, 1, 1, 1}` |  |  |
| `align` | `Align` | `Align::Left` | Left, Center, Right | Where each line sits across the element's rect |
| `valign` | `VAlign` | `VAlign::Top` | Top, Middle, Bottom | Where the block of lines sits in the rect, which does not bound it |
| `shadow` | `glm::vec4` | `{0, 0, 0, 0}` |  | A drop shadow, so it reads over the scene; none while clear |
| `wrap` | `bool` | `false` |  | Breaks a line too wide for the element |

### UIToggle

Makes a UIButton a switch, which a click turns on or off. `src/engine/ecs/component/ui/ui_toggle.h`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `on` | `bool` | `false` |  | Set by a click; write it to set the toggle |
| `onColor` | `glm::vec4` | `{0, 0, 0, 0}` |  | The button at rest while on; clear keeps Normal Color |
| `knob` | `EntityId` | `{}` |  | At its parent's left end when off, the right when on: best the button's child; none for no knob |
