# Components

Every component that a scene file keeps, with the fields you can author and what each is for. Look here for a field's name, its range or its default. The part's own page says how to use it.

<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->

Two have no table. `ScriptComponent` holds an entity's behaviors, and the class of each lists its own fields ([Behaviors in a game](../script/using.md)). `Hierarchy` holds the entity's parent, as [its page](../ecs/hierarchy.md) says.

## Animation

### Animation

An animation that moves, turns and scales its entity. `#include "ecs/component/animation/animation.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `position` | `AnimationTrack<glm::vec3>` |  |  | Keys where its Transform stands |
| `rotation` | `AnimationTrack<glm::quat>` |  |  | Keys how its Transform turns |
| `scale` | `AnimationTrack<glm::vec3>` |  |  | Keys its Transform's size |
| `length` | `float` | `0` | 0 to 100000 | Seconds it runs at least; 0 runs to its last key |
| `speed` | `float` | `1` | 0 to 10 | Multiplies the simulation's time |
| `looping` | `bool` | `true` |  | Wraps at its end rather than stopping |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |

### AnimationTrack

Keyframes of type T in order of time, with an easing curve between them. It is a value that a component above holds. `#include "ecs/component/animation/animation.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `easing` | `Easing` | `Easing::Linear` | linear, easeInQuad, easeOutQuad, easeInOutQuad, easeInCubic, easeOutCubic, easeInOutCubic, easeInQuart, easeOutQuart, easeInOutQuart, easeInQuint, easeOutQuint, easeInOutQuint, easeInSine, easeOutSine, easeInOutSine, easeInExpo, easeOutExpo, easeInOutExpo, easeInCirc, easeOutCirc, easeInOutCirc, easeInBack, easeOutBack, easeInOutBack, easeInElastic, easeOutElastic, easeInOutElastic, easeInBounce, easeOutBounce, easeInOutBounce | The curve each segment between two keys eases through |
| `keyframes` | `std::vector<Keyframe<T>>` |  |  | Its keys, in time order; two at one time keep the order they were added in |

### Keyframe

One key of a track: the value at a time. It is a value that a component above holds. `#include "ecs/component/animation/animation.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `t` | `float` | `0` |  | Its time, in the unit the track is read at: mostly seconds |
| `v` | `T` | `{}` |  | The value at that time |

### Animator

Plays clips on a rig: it holds the skeleton, the clip and the position in the clip. `#include "ecs/component/animation/animator.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `skeleton` | `AssetRef<SkeletonAsset>` |  |  | The rig it poses; none poses nothing |
| `clip` | `AssetRef<AnimationClipAsset>` |  |  | The clip playing on it; none holds the bind pose |
| `speedClips` | `std::vector<SpeedClip>` |  |  | Clips played by how fast the character goes, each stance's slowest first: idle, walk, run |
| `speed` | `float` | `1` | -10 to 10 | Multiplies the simulation's time |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |
| `looping` | `bool` | `true` |  | Wraps at the clip's end rather than stopping |

### SpeedClip

A clip that an Animator plays in a stance from a given speed up, until the next clip's of that stance. It is a value that a component above holds. `#include "ecs/component/animation/animator.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `clip` | `AssetRef<AnimationClipAsset>` |  |  |  |
| `fromSpeed` | `float` | `0` | 0 to 100 | Played from this speed up, until the next clip's of its stance |
| `stance` | `Stance` | `Stance::Standing` | Standing, Crouched, Prone | Played only while the character holds itself so |
| `naturalSpeed` | `float` | `0` | 0 to 100 | How fast the clip carries the character at its own rate, so playBySpeed matches the feet; 0 plays it at the Animator's speed |

### BoneSocket

Makes an entity follow one bone of a rig, such as a weapon in a hand. `#include "ecs/component/animation/bone_socket.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `bone` | `std::string` |  |  | The bone of the rig above that it follows, by name; none places nothing |
| `offset` | `Transform` |  |  | Where it sits on that bone |

## Audio

### AudioListener

The ear of the scene: spatial sounds are heard from where its entity is and how it is turned. `#include "ecs/component/audio/audio_listener.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `active` | `bool` | `true` |  | One listener is heard: of several, the lowest-numbered entity |
| `volume` | `float` | `1` | 0 to 1 | Gain for everything it hears, under the player's volume |

### AudioSource

Plays one sound at a time, in the world or without a place. `#include "ecs/component/audio/audio_source.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `clip` | `AssetRef<AudioClipAsset>` |  |  | The sound it plays |
| `volume` | `float` | `1` | 0 to 2 | Gain, multiplied into the listener's |
| `pitch` | `float` | `1` | 0.1 to 4 | Playback rate; it shifts the pitch too |
| `loop` | `bool` | `false` |  | Starts over at the end |
| `bus` | `std::string` |  |  | One of the project's soundBuses, read when the sound starts. The player sets its volume under the master. Empty plays it on the project's defaultSoundBus |
| `spatial` | `bool` | `true` |  | Placed in the world, fading with distance; off for music and UI |
| `playOnStart` | `bool` | `true` |  | Starts by itself on Play, never while a scene is only open |
| `minDistance` | `float` | `1` | 0 to 1000 | Full volume inside this radius: the emitter's size |
| `maxDistance` | `float` | `50` | 0 to 5000 | Silent at this radius |
| `rolloff` | `Audio::Rolloff` | `Audio::Rolloff::Linear` | Linear, Inverse | Between the two: Linear straight, Inverse steep near the source |
| `acoustics` | `bool` | `true` |  | Shaped by the colliders: muffled behind a wall, ringing in a room; off to cut through |
| `priority` | `int` | `0` | -100 to 100 | When too many play, the lower priority gives way |

### Footsteps

Makes a character's steps and landings heard, on the entity of its CharacterController: FootstepSystem plays the GroundSound underfoot at each footstep marker of the clip its rig plays, and as it lands out of the air. `#include "ecs/component/audio/footsteps.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `volume` | `float` | `1` | 0 to 2 | How loud its steps and landings are |
| `crouchedVolume` | `float` | `0.5` | 0 to 2 | How loud its steps are crouched or prone |
| `spread` | `float` | `0.15` | 0 to 1 | How much each step's pitch and loudness change at random, as a share, so that a stride does not repeat |

### GroundSound

What a body sounds like underfoot, and every body below it that has none of its own. `#include "ecs/component/audio/ground_sound.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `step` | `AssetRef<AudioClipAsset>` |  |  | Played at each footstep on it; none is silent |
| `land` | `AssetRef<AudioClipAsset>` |  |  | Played as a character lands on it; none is silent |

## Effect

### Decal

A material laid onto the surfaces inside the unit cube of its Transform, such as a splat, a scorch mark or a dent. `#include "ecs/component/effect/decal.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `material` | `AssetRef<MaterialAsset>` |  |  | What it lays: its color, roughness, metal and occlusion, and its normal map; its albedo map's alpha is the shape |
| `color` | `glm::vec3` | `glm::vec3(1)` |  | Multiplies the material's albedo, so one material serves every color |
| `angleFade` | `float` | `0.5` | 0 to 1 | How wide the fade is as the surface turns away from the projector; 0 is a hard cut |
| `strength` | `float` | `1` | 0 to 1 | Fades the whole decal, color and surface alike; the material's opacity is the share of its color that covers |
| `landsOn` | `LandsOn` | `LandsOn::Scenery` | Scenery, Movable, All | Scenery for what never moves, Movable for paint a moving thing wears, All for both |

### ParticleEmitter

Gives off particles that the CPU simulates: fire, smoke, sparks, impacts, trails, heat haze. `#include "ecs/component/effect/particle_emitter.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `emitting` | `bool` | `true` |  |  |
| `rate` | `float` | `30` | 0 to 5000 | Particles a second |
| `ratePerMeter` | `float` | `0` | 0 to 1000 | Particles a meter it travels, besides the rate: a trail behind a mover |
| `burst` | `uint32_t` | `0` | 0 to 50000 | Particles born at once, besides the rates |
| `burstOnStart` | `bool` | `true` |  | Fires the burst by itself as the emitter appears; off, it waits for a behavior to set bursting |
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
| `sizeOverLife` | `Curve` | `{{{0, 1}, {1, 0.08}}}` | 0 to 10 | Multiplies the size it was born with |
| `color` | `Gradient` | `{{{0, {1, 0.8, 0.4, 1}}, {1, {1, 0.2, 0, 0}}}}` |  | Its color over its life; alpha fades it |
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
| `sheetColumns` | `uint32_t` | `1` | 1 to 16384 | The texture as a sheet of frames, read left to right from the top |
| `sheetRows` | `uint32_t` | `1` | 1 to 16384 | The texture as a sheet of frames, read left to right from the top |
| `sheetFps` | `float` | `0` | 0 to 120 | Frames a second, looping; 0 plays the sheet once a life |
| `randomFrame` | `bool` | `false` |  | Each particle starts on a frame of its own |
| `sheetBlend` | `bool` | `false` |  | Each frame fades into the next: a slow flipbook moves smoothly |
| `collide` | `bool` | `false` |  | Strikes the physics world's bodies, a ray each step |
| `bounce` | `float` | `0.3` | 0 to 1 | The share of its speed into a surface it keeps |
| `lifeLostOnHit` | `float` | `0` | 0 to 1 | The share of its whole life a strike takes; 1 ends it |
| `seenBy` | `SeenBy` | `SeenBy::All` | All, AllButEye, EyeOnly, Viewmodel | Who draws its particles, as for a Mesh |

## Landscape

### Terrain

Puts a terrain asset in the world, centered on the entity. `#include "ecs/component/landscape/terrain.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `terrain` | `AssetRef<TerrainAsset>` |  |  |  |
| `castShadows` | `bool` | `true` |  | Whether its ground casts shadows, and its plants where their layer does |
| `groundSounds` | `std::vector<GroundSound>` | `{}` |  | What each painted layer sounds like underfoot, in the layers' order |

### Water

Makes the surface of an entity's Mesh water, which bodies float on. `#include "ecs/component/landscape/water.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `waves` | `float` | `0` | 0 to 1 | Share of the scene's waves moving it: 0 a pond, 1 the sea |
| `ripples` | `float` | `0.5` | 0 to 1 | Share of the scene's ripples it shows: 1 open water |
| `flow` | `float` | `0` | -20 to 20 | How fast it runs along the mesh's +U: a river's strip |
| `depth` | `float` | `10` | 0 to 1000 | How far below its surface it reaches; 0 has no bottom |
| `foam` | `float` | `0` | 0 to 1 | How readily its squeezed crests whiten: 0 never |
| `waterline` | `float` | `0` | 0 to 10 | Foam where it meets what stands in it; 0 none |

## Light

### IrradianceVolume

Indirect light for the inside of a box, from a grid of probes. `#include "ecs/component/light/irradiance_volume.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `halfExtents` | `glm::vec3` | `glm::vec3(10, 5, 10)` | 0.1 to 1000 | Half its box, in meters |
| `spacing` | `float` | `2.5` | 0.1 to 100 | How far apart its probes stand at most, in meters; less is finer light and a longer bake |
| `blendDistance` | `float` | `1` | 0 to 50 | How far inside the box its light fades in; 0 is a hard edge |

### Light

A light in the scene, placed and turned by the entity's Transform. `#include "ecs/component/light/light.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `type` | `LightType` | `LightType::Directional` | Directional, Point, Spot | A sun, a point lamp or a spot |
| `color` | `glm::vec3` | `{1, 1, 1}` |  |  |
| `intensity` | `float` | `1` | 0 to 100000 | How bright: the default sun is 3, a room's lamp about 10 |
| `radius` | `float` | `10` | 0.1 to 1000 | How far a lamp or a spot reaches |
| `innerConeAngle` | `float` | `0.5` | 0 to 1.5708 | A spot's cone at full brightness |
| `outerConeAngle` | `float` | `0.785` | 0 to 1.5708 | A spot's cone where its light ends |
| `shadows` | `LightShadows` | `LightShadows::Live` | None, Live, Baked | Live, drawn each frame; Baked, for one that never moves: fixed meshes' shadows in it are baked |
| `shadowDistance` | `float` | `100` | 1 to 1000 | How far from the camera a sun's shadows reach |
| `shadowPriority` | `int` | `0` | -100 to 100 | When the atlas is full, the highest keep their shadows, then the nearest |
| `sourceRadius` | `float` | `glm::radians(0.5)` | 0 to 2 | Its source's size: a larger one has a wider highlight and softer baked shadows; the sun is 0.27 deg |
| `flicker` | `float` | `0` | 0 to 1 | How deep it wavers, as a fire does: 0 steady, 1 to dark |
| `inCaptures` | `bool` | `true` |  | Off for one that never holds still, or nearby probes never settle |

### ReflectionProbe

Reflections and indirect light for the inside of a box, such as a room. `#include "ecs/component/light/reflection_probe.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `halfExtents` | `glm::vec3` | `glm::vec3(5)` | 0.1 to 1000 | Half its box, which should match the room's walls |
| `falloff` | `float` | `0.2` | 0 to 1 | The share of the box over which it fades into a larger probe around it, or the sky |

## Net

### NetLocal

Keeps an entity and everything below it off the network, so that each end runs its own copy. `#include "ecs/component/net/net_local.h"`.

It has no fields to author.

## Physics

### Buoyancy

Makes a dynamic Rigidbody float on the water it is in. `#include "ecs/component/physics/buoyancy.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `buoyancy` | `float` | `2.2` | 0 to 20 | Lift wholly under, in gravities: above 1 it floats |
| `drag` | `float` | `1.6` | 0 to 50 | How fast its speed through the water decays, wholly under |
| `righting` | `float` | `6` | 0 to 100 | How fast it turns to lie along the surface |

### CharacterController

Moves a character: it turns a wanted direction into velocity on a Rigidbody, and reports what the character stands on. `#include "ecs/component/physics/character_controller.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `jumpSpeed` | `float` | `5` | 0 to 100 | Upward speed a jump starts at |
| `acceleration` | `float` | `40` | 0 to 1000 | How fast its velocity closes on the direction asked for |
| `airControl` | `float` | `0.25` | 0 to 1 | The share of that acceleration it has in the air |
| `maxSlopeAngle` | `float` | `50` | 0 to 90 | Steeper than this, in degrees, holds nothing up: it slides |
| `canBeShoved` | `bool` | `false` |  | Coasts on a push nobody steered, such as a blast's; off, steering takes it back at once |
| `coastDrag` | `float` | `0` | 0 to 1000 | How fast a shove's or a slide's speed fades, besides the ground's grip |
| `stepHeight` | `float` | `0.4` | 0 to 10 | Tallest thing it climbs instead of stopping; 0 makes a curb a wall |
| `stepClimbTime` | `float` | `0.12` | 0 to 10 | Seconds a climb of the full step height takes; 0 climbs in one tick |
| `climbSpeed` | `float` | `3` | 0 to 100 | Up or down a face while gameplay holds it to one |
| `canCrouch` | `bool` | `true` |  | Crouches when asked; off, asking does nothing |
| `crouchHeight` | `float` | `1` | 0.1 to 10 | The capsule's whole height crouched, caps included; its feet stay put |
| `canGoProne` | `bool` | `false` |  | Lies prone when asked; off, asking does nothing |
| `proneHeight` | `float` | `0.6` | 0.1 to 10 | The capsule's whole height lying prone, caps included; its feet stay put |
| `canSlide` | `bool` | `false` |  | Slides when asked at a crouch, so only with canCrouch on; off, asking does nothing |
| `slideSpeed` | `float` | `7` | 0 to 100 | The speed a slide starts at, unless it moves faster already; it coasts from there |

### CharacterEye

The eye of a first-person character, on a child of its CharacterController: it has the same share of the capsule's height in every stance, and moves there smoothly as the stance changes. `#include "ecs/component/physics/character_eye.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `easeTime` | `float` | `0.12` | 0 to 10 | Seconds until a change of stance has a tenth of its way left; 0 moves it at once |

### Collider

The shape that an entity collides as, made of one part or more in the frame of its Transform. `#include "ecs/component/physics/collider.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `isTrigger` | `bool` | `false` |  | Reports overlaps as events and is never pushed |
| `enabled` | `bool` | `true` |  | Off: inert, with no contacts and no debug drawing; for pooled objects |
| `parts` | `std::vector<ColliderPart>` | `{ ColliderPart{} }` |  | One or more parts in the entity's frame; a unit box by default |

### ColliderPart

One shape of a collider, in the entity's local frame. It is a value that a component above holds. `#include "ecs/component/physics/collider.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `shape` | `ColliderShape` | `ColliderShape::Box` | Box, Capsule, Mesh, Terrain | Which of its fields it reads: a box's, a capsule's or a mesh's |
| `center` | `glm::vec3` | `{0, 0, 0}` |  | Offset from the entity's origin |
| `halfExtents` | `glm::vec3` | `{0.5, 0.5, 0.5}` | 0.01 to 1000 | A box's half sizes |
| `radius` | `float` | `0.5` | 0.01 to 1000 | A capsule's radius |
| `halfHeight` | `float` | `0.5` | 0 to 1000 | Half a capsule's segment, caps excluded: 0 is a sphere |
| `mesh` | `AssetRef<MeshAsset>` | `{}` |  | The mesh whose triangles it is |
| `meshScale` | `glm::vec3` | `{1, 1, 1}` | 0.001 to 1000 | Scales every vertex, as the Transform's scale does not |

### Joint

Ties this entity's body to another one, at a point on each. `#include "ecs/component/physics/joint.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `type` | `Physics::JointType` | `Physics::JointType::Point` | Point, Distance | Point holds the anchors together, Distance a length apart |
| `connected` | `EntityId` | `{}` |  | The body it is tied to; none, or itself, turns it off |
| `anchor` | `glm::vec3` | `{0, 0, 0}` |  | On this body, in its frame |
| `connectedAnchor` | `glm::vec3` | `{0, 0, 0}` |  | On the other body, in its frame |
| `distance` | `float` | `-1` | -1 to 1000 | Held apart by this; negative takes it from the first tick |
| `stiffness` | `float` | `1` | 0 to 1 | How hard drifted anchors are pulled back, 0 to 1: at 0 drift is left |
| `holdTorque` | `float` | `0` | 0 to 10000 | Most torque spent holding their angle; 0 leaves it free |
| `holdHertz` | `float` | `8` |  | How fast that torque brings the angle back, in hertz, above zero: a stiffer hold sags less under a load |
| `collideConnected` | `bool` | `false` |  | Whether the two still collide: off, as jointed bodies overlap at the joint and would fight |

### Ragdoll

Lets the physics move a rig, or the animation. `#include "ecs/component/physics/ragdoll.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `active` | `bool` | `false` |  | On, physics poses the rig; off, the bodies follow the animation |
| `root` | `EntityId` | `{}` |  | The node its bones' bodies are grouped under |
| `rigScale` | `float` | `1` |  | The rig's world scale when its bones were built |
| `bones` | `std::vector<RagdollBone>` |  |  | One per simulated bone |

### RagdollBone

One bone of a ragdoll, and the body that stands for it. It is a value that a component above holds. `#include "ecs/component/physics/ragdoll.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `bone` | `int32_t` | `-1` |  | The rig's bone it is, by index |
| `body` | `EntityId` | `{}` |  | The entity simulating it |
| `bodyFromBone` | `glm::mat4` | `glm::mat4(1)` |  | The bone as its body sees it: bone space to body space |

### Rigidbody

Makes an entity a body that the physics moves: how it moves, its material and its mass. `#include "ecs/component/physics/rigidbody.h"`.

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
| `surfaceVelocity` | `glm::vec3` | `{0, 0, 0}` | -1000 to 1000 | How fast its surface runs along itself, in its own axes, as a belt's: it carries what lies on it |
| `gravityScale` | `float` | `1` | 0 to 3 | Multiplies the world's gravity: 0 floats; a pull past vkmPhysics' MAX_ACCELERATION leaves it out |
| `layer` | `int` | `1` |  | The layer it is on, one bit; None collides with nothing |
| `collidesWith` | `int` | `~0` |  | A pair collides only if each is in the other's layers |
| `freezeRotation` | `bool` | `false` |  | Contacts never turn it |
| `canSleep` | `bool` | `true` |  | Off for one whose contacts a script must hear of while it rests |

## Render

### Camera

A camera: how it projects, and whether the game may look through it. `#include "ecs/component/render/camera.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `projection` | `ProjectionType` | `ProjectionType::Perspective` | Perspective, Orthographic |  |
| `fovY` | `float` | `glm::radians(70)` | 0.1745 to 2.967 | The vertical field of view |
| `takesPlayerFov` | `bool` | `false` |  | Draws at the player's field of view, once they chose one, in place of fovY |
| `orthoHeight` | `float` | `10` | 0.1 to 1000 | Half the view's height, in meters |
| `aspect` | `float` | `0` | 0 to 10 | Width over height; 0 follows the viewport |
| `zNear` | `float` | `0.1` | 0.001 to 100000 | Nearer than this is not drawn |
| `zFar` | `float` | `1000` | 0.01 to 100000 | Farther than this is not drawn |
| `active` | `bool` | `true` |  | Whether the game may draw through it |
| `viewmodelFovY` | `float` | `0` | 0 to 2.967 | The FOV arms and a weapon draw at; 0 is the camera's |

### FollowCamera

Makes a camera the player's view: it follows an entity from behind, moving closer when a wall is in the way. `#include "ecs/component/render/follow_camera.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `target` | `EntityId` |  |  | The entity it follows; none leaves it where it is |
| `distance` | `float` | `4.5` | 0 to 100 | How far behind it sits with nothing in the way |
| `height` | `float` | `1` | -10 to 10 | How high over the target's origin it orbits |
| `lookAction` | `std::string` |  |  | An action held to orbit it with the pointer, such as Look |
| `sensitivity` | `float` | `0.0035` | 0 to 0.1 | Radians it turns for each step the pointer moves |
| `minPitch` | `float` | `glm::radians(-70)` | -1.5533 to 1.5533 | The lowest it looks |
| `maxPitch` | `float` | `glm::radians(60)` | -1.5533 to 1.5533 | The highest it looks |
| `glide` | `float` | `0` | 0 to 10 | Seconds it takes to move from where it stands to behind its target as it starts following; 0 cuts |

### LOD

Coarser meshes that take the place of the entity's Mesh as it gets farther away. `#include "ecs/component/render/lod.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `levels` | `std::vector<LODLevel>` |  |  | Near to far; the Mesh draws before them all |
| `bias` | `float` | `1` | 0.1 to 4 | Scales every level's range: above 1 keeps detail further out |

### LODLevel

A coarser mesh, drawn from a given distance on. It is a value that a component above holds. `#include "ecs/component/render/lod.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `mesh` | `AssetRef<MeshAsset>` |  |  | The mesh it draws; none draws the Mesh's own |
| `fromDistance` | `float` | `0` | 0 to 100000 | Drawn from this far out at a 60-degree field of view, until the next level's |

### Mesh

Draws a mesh with a material at the entity. `#include "ecs/component/render/mesh.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `mesh` | `AssetRef<MeshAsset>` |  |  |  |
| `material` | `AssetRef<MaterialAsset>` |  |  |  |
| `color` | `glm::vec3` | `glm::vec3(1)` |  | Multiplies the material's albedo, so one material serves every color |
| `castShadows` | `bool` | `true` |  |  |
| `seenBy` | `SeenBy` | `SeenBy::All` | All, AllButEye, EyeOnly, Viewmodel | Who draws it through a scene camera; the editor's view draws all |
| `movable` | `bool` | `true` |  | Off for scenery that never moves: the renderer keeps its work |

### Outline

Draws a line of one color around the Mesh on this entity. `#include "ecs/component/render/outline.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `color` | `glm::vec3` | `{1, 0.55, 0.1}` |  | Shown as the tonemap shows it, however bright the scene |
| `width` | `float` | `2` | 0 to 8 | Pixels of the window |
| `throughWalls` | `bool` | `false` |  | Drawn where something stands in front of the mesh too |
| `enabled` | `bool` | `true` |  | Off costs nothing |

## Scene

### Hidden

Hides an entity and everything below it: nothing there is drawn, gives light, makes a sound or takes the pointer. `#include "ecs/component/scene/hidden.h"`.

It has no fields to author.

### Name

A name for people to read. `#include "ecs/component/scene/name.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `value` | `char[64]` | `{}` |  | UTF-8, null-terminated: 63 bytes at most |

### Transform

Where an entity is, how it is turned and how large it is, relative to its parent, or to the world when it has none. `#include "ecs/component/scene/transform.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `position` | `glm::vec3` | `{0, 0, 0}` |  |  |
| `rotation` | `glm::quat` | `{1, 0, 0, 0}` |  |  |
| `scale` | `glm::vec3` | `{1, 1, 1}` |  |  |

## UI

### UIButton

A button, drawn over the rectangle of its element. `#include "ecs/component/ui/ui_button.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `normalColor` | `glm::vec4` | `{0.18, 0.2, 0.26, 0.95}` |  |  |
| `hoverColor` | `glm::vec4` | `{0.26, 0.3, 0.4, 0.95}` |  |  |
| `pressedColor` | `glm::vec4` | `{0.12, 0.14, 0.18, 0.95}` |  |  |
| `disabledColor` | `glm::vec4` | `{0.15, 0.15, 0.17, 0.6}` |  |  |
| `shape` | `UIShape` |  |  | Corners, edge and fade, whatever state colors it |
| `interactable` | `bool` | `true` |  | Off it takes no clicks and draws in Disabled Color |

### UIShape

How a filled rectangle looks besides its color: its corners, its border and a gradient. It is a value that a component above holds. `#include "ecs/component/ui/ui_shape.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `cornerRadius` | `float` | `0` | 0 to 4096 | Corner rounding in reference pixels |
| `borderWidth` | `float` | `0` | 0 to 512 | An edge drawn inside the rect; 0 is none |
| `borderColor` | `glm::vec4` | `{1, 1, 1, 1}` |  |  |
| `gradient` | `bool` | `false` |  | Fades the fill to Bottom Color at the bottom edge |
| `bottomColor` | `glm::vec4` | `{1, 1, 1, 1}` |  | The fill at the bottom edge, while Gradient is on |

### UICanvas

The root of one layer of UI on the screen. `#include "ecs/component/ui/ui_canvas.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `referenceHeight` | `float` | `1080` | 0 to 8192 | The height it is laid out at, scaled to the view's; 0 draws it at its own size |
| `referenceWidth` | `float` | `0` | 0 to 8192 | The width that it needs: in a view too narrow for it, all of it is drawn smaller; 0 looks at the height alone |
| `sortOrder` | `int32_t` | `0` | -1000 to 1000 | Higher draws on top across canvases |
| `pausesGame` | `bool` | `false` |  | While it shows, the world stands still, the cursor is free and the canvases under it hide |
| `toggleAction` | `std::string` |  |  | An action whose press shows or hides it, such as Menu, unless another menu is on top |
| `backAction` | `std::string` |  |  | An action whose press closes it while it is the menu on top, back to the menu it was opened over |

### UIChoice

Lets the player choose one of several options with two UIButtons. `#include "ecs/component/ui/ui_choice.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `options` | `std::vector<std::string>` |  |  | What its text shows, one a line, in step order |
| `index` | `int` | `0` |  | Stepped by the arrows; write it to set it; out of range shows nothing |
| `back` | `EntityId` | `{}` |  | The UI Button stepping toward the first option |
| `next` | `EntityId` | `{}` |  | The UI Button stepping toward the last |
| `text` | `EntityId` | `{}` |  | Its UI Text shows the option: best a child; none for no text |

### UIElement

The rectangle of a part of the UI. `#include "ecs/component/ui/ui_element.h"`.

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

### UIHint

Words about its element, which another element's UIText shows while the pointer is over it or anything below it: a line at the foot of a settings screen that says what the row under the pointer does. `#include "ecs/component/ui/ui_hint.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `text` | `std::string` |  |  | What its element does, in a few words |
| `line` | `EntityId` | `{}` |  | The UI Text that shows them while the pointer is over the element or anything below it |

### UIImage

Fills the rectangle of its element with a color, or with a texture multiplied by it. `#include "ecs/component/ui/ui_image.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `color` | `glm::vec4` | `{1, 1, 1, 1}` |  | The tint, or the fill with no texture |
| `shape` | `UIShape` |  |  | Corners, edge and fade; flat at its defaults |
| `texture` | `AssetRef<TextureAsset>` |  |  | The picture stretched over it; none fills with the color |

### UIKeyBinding

Makes a UIButton show the key of an action in its UIText. `#include "ecs/component/ui/ui_key_binding.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `action` | `std::string` |  |  | The action it shows and rebinds, such as Jump |
| `scale` | `float` | `1` | -1 to 1 | Its key's: -1 for the one that pushes the action below zero, such as A on Move/Right |
| `prompt` | `std::string` | `"..."` |  | What its text shows while it waits for the key |

### UIScroll

Lets the content of an element scroll inside it, and cuts off what lies outside. `#include "ecs/component/ui/ui_scroll.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `offset` | `glm::vec2` | `{0, 0}` |  | How far the content has scrolled, in reference pixels |
| `wheelStep` | `float` | `60` | 1 to 500 | Reference pixels a wheel notch moves it |

### UISetting

Ties the UISlider, UIToggle or UIChoice on its entity to one of the player's choices, which the engine keeps. `#include "ecs/component/ui/ui_setting.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `choice` | `Choice` | `Choice::Volume` | Volume, MouseSensitivity, InvertY, FieldOfView, Quality, Shadows, SoftShadows, AntiAliasing, TextureFiltering, AmbientOcclusion, Reflections, Bloom, RenderScale, Fullscreen, VSync, FrameCap, ShowStats, Game | The player's choice its control shows and sets |
| `readout` | `EntityId` | `{}` |  | Its UI Text shows the quantity in its unit, such as 65%: best the control's child; none for no number. The other choices show themselves |
| `name` | `std::string` | `{}` |  | For Volume: one of the project's soundBuses, or empty for the master volume. For Game: one of the project's choices. The others have no name |

### UISlider

Lets the player set a value by dragging along a UIButton, which is the track. `#include "ecs/component/ui/ui_slider.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `value` | `float` | `0` |  | Set by a drag, within its range; write it to set the slider |
| `minValue` | `float` | `0` |  | The value at the track's left end |
| `maxValue` | `float` | `1` |  | The value at its right end |
| `step` | `float` | `0` |  | What a drag snaps to, from Min Value; 0 is continuous |
| `fill` | `EntityId` | `{}` |  | Grown to the value: best the track's child; none for no fill |
| `knob` | `EntityId` | `{}` |  | Stood at the value: best the track's child; none for no knob |

### UIStack

Places the children of an element one after another, in the order of the siblings. `#include "ecs/component/ui/ui_stack.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `axis` | `Axis` | `Axis::Vertical` | Vertical, Horizontal | Vertical lays the children top to bottom, Horizontal left to right |
| `spacing` | `float` | `0` | 0 to 1000 | Reference pixels between one child and the next |

### UIStats

Makes the UIText on its entity show how the game runs, each read as its label and its value, such as "FPS 144  PING 32 MS". `#include "ecs/component/ui/ui_stats.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `reads` | `std::vector<Read>` | `{Read::FrameRate, Read::Ping}` | FrameRate, Low1, Low01, FrameTime, Cpu, Gpu, Latency, Ping, Loss | What the text shows, in this order. Each is what the last whole second held, and the lows what the latest frames held; one that nothing measured is left out |
| `stacked` | `bool` | `false` |  | One read on each line, not all on one |

### UITab

Makes a UIButton a tab: a click shows its page and hides the pages of the tabs beside it, those under the same parent. `#include "ecs/component/ui/ui_tab.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `page` | `EntityId` | `{}` |  | The element a click on the tab shows, hiding the pages of the tabs beside it |
| `onColor` | `glm::vec4` | `{0, 0, 0, 0}` |  | The button at rest while its page shows; clear keeps Normal Color |

### UIText

Text in the rectangle of its element, on one line or more. `#include "ecs/component/ui/ui_text.h"`.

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
| `capitals` | `bool` | `false` |  | Draws every letter as a capital, whatever the text holds; the sharp s as SS |

### UITextField

Makes a UIButton with a UIText a field that the player types into. `#include "ecs/component/ui/ui_text_field.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `caret` | `EntityId` | `{}` |  | A thin UI Image at the caret, blinking while it has the focus and clear otherwise: best its child; none for no caret |
| `maxLength` | `uint32_t` | `0` |  | The most characters the player can type into it; 0 for any number |

### UIToggle

Makes a UIButton a switch, which a click turns on or off. `#include "ecs/component/ui/ui_toggle.h"`.

| Field | Type | Default | Range or names | What it is for |
|---|---|---|---|---|
| `on` | `bool` | `false` |  | Set by a click; write it to set the toggle |
| `onColor` | `glm::vec4` | `{0, 0, 0, 0}` |  | The button at rest while on; clear keeps Normal Color |
| `knob` | `EntityId` | `{}` |  | At its parent's left end when off, the right when on: best the button's child; none for no knob |
