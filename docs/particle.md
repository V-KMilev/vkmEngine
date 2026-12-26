# Particles

Particles are the small things an effect is made of: the flames of a fire, the smoke above it, the sparks of a hit, the dust behind a wheel. You say how many there are, how they start and how they change, and the engine moves and draws them. Read this page before you make an effect, or before you change how particles are simulated.

## The ideas

- **An emitter** is an entity with a `ParticleEmitter`. Its fields say everything about the effect. The Play button on its card shows the effect in the editor, also while you change them.
- **A particle** is born at the emitter, flies, drifts in the [wind](weather/using.md#the-wind) if it has `drag`, changes as it ages, and dies. It has no entity of its own.
- **A shape** says where particles are born and which way they leave: from a point, a ball, half a ball, a cone, a box or a disc.
- **A burst** is many particles at once, for a hit or an explosion. A rate is so many a second, for a fire that burns on, or so many a meter that the emitter travels (`ratePerMeter`), for the dust behind a wheel.
- **A blend** says how a particle joins the picture. `Additive` gives off light, as fire does. `Alpha` is lit by the scene, as smoke is; its `emission` is the share of its color that it gives off by itself, as the fire inside the smoke does. `Distortion` bends what is behind it, as hot air does.
- **The look** is a soft disc, or a picture that you give. A picture can hold many frames, so a puff of smoke moves by itself.
- **A trail** is a strip behind each particle. A stretched one is long in the direction it flies, as a spark.

## How an effect runs

Particles run once a frame, on the game's time, so they stop when the game pauses. In each frame the engine goes through the emitters, side by side on its thread pool. It moves the particles that live, removes the dead, and makes the new ones. Then it hands them all to the renderer, which draws them after the solid things of the world.

Each emitter draws its random numbers from a generator of its own, seeded from its entity. So an effect plays the same whatever other emitters run beside it, and a world loaded again shows the same particles.

They are only for the eye. Nothing in the game's rules should depend on a particle, because two computers in one network game do not show exactly the same ones. A server makes none at all. It only removes the entity of an emitter with `destroyWhenSpent`, once the last particle would be gone.

## Making an effect

The quickest start is one of [the editor's ready-made effects](editor/using.md#creating): a campfire, a torch, a plume of smoke or an explosion. Create it, open its prefab and change what you like. Its pictures serve your own emitters too.

Most effects are prefabs that a behavior places where something happened. For one puff, turn `emitting` off, set a `burst`, and turn `destroyWhenSpent` on. The effect then fires once and removes itself, and the behavior needs one line:

```cpp
instantiate(impact, Transform{hit->point});   // impact is a PrefabRef field
```

It fires on this computer only. An effect that every player should see is [played from a count](recipes/events-and-network.md#play-an-effect-for-every-player) that the server raises.

An emitter that stays can fire its burst again and again, as the smoke at a muzzle does with each shot. Turn its `burstOnStart` off, so that it does not also fire as it appears. Then set `bursting` for each burst, and the engine clears it once the burst has fired:

```cpp
get<ParticleEmitter>().bursting = true;
```

How many particles a burst has stays in the prefab, as its `burst`. While you edit, every effect of the scene plays, but a burst fires only for what is selected and all under it, over and over, whether it fires on start or waits for a behavior.

Some things are easy to get wrong:

- **Particles neither follow their emitter nor take its scale.** `inheritVelocity` gives them its speed, and `follow` takes them along, as in a torch that is carried. A larger effect needs a larger `size` and `speed`.
- **`destroyWhenSpent` waits for the end.** It removes the entity, and everything under it, once it no longer emits and its last particle has died. Hiding the emitter takes its particles, so that is its end too. One that has given off nothing yet stays, because a behavior may still fire it.
- **How many particles live at once follows from your numbers:** a rate times the `lifetime`, and the `burst`. An emitter with 50,000 (`ParticleEmitter::MAX_PARTICLES`) makes no more until some die, and the log says so.
- **A particle that collides never hits its own emitter's entity.** A hit takes `lifeLostOnHit` only when the particle comes in faster than one that is settling on the ground.
- **Particles cast no shadow, and no reflection or light probe sees them.** So of the choices of `seenBy`, `AllButEye` shows none, and `EyeOnly` is the same as `All`. With `Viewmodel`, they are drawn through [the viewmodel](render/using.md#the-viewmodel)'s lens, so a muzzle flash stays on the barrel.
- **A particle of `Distortion` reads its `texture` as a normal map,** which says how it bends what is behind.

## Light and looks

- **Order.** Additive particles are drawn first, then alpha ones, then distortion ones, which bend all that was drawn before them. Within one blend, trails are drawn after the rest. What lies behind a see-through surface, such as smoke behind a window, is seen through it, and a cloud that a pane cuts is parted at the pane. Of several surfaces in a row only the nearest counts: smoke between two panes lies under both.
- **Thick smoke** is drawn at half the resolution and laid over the picture, without bleeding onto what stands in front of it.
- **A particle fades where it comes near a surface,** over its `softness`'s share of its size. Lower it for a flame on the ground, which would lose its foot.
- **`lightIntensity` lets an effect light the scene,** as a fireball's flash does. All live particles of the emitter share one point light in their middle. Each adds its part by its alpha, so the light fades and dies with them. This light casts no shadow, and no baked light or probe sees it. For a fire that probes should see, add a `Light` that flickers.

## What it talks to

- **[script](script.md)** places effects and fires bursts.
- **[ecs](ecs.md)** says where each emitter is in this frame. A hidden emitter shows nothing.
- **[physics](physics.md)** answers the rays of particles that collide.
- **[render](render.md)** draws the particles, and takes the light they give off.
- **[editor](editor.md)** plays the effects while the game does not run. An emitter's card holds, restarts and stops them.

## Go deeper

| To | Read |
|---|---|
| See every field of an emitter, with its range | [Components](reference/components.md#effect) |
| Place an effect where a shot hits | [Make a prefab appear](recipes/moving-and-acting.md#make-a-prefab-appear) |
| Light a scene | [Lighting a scene](render/lighting.md) |
| See how the drawing is ordered among the other passes | [Inside the renderer](render/inside.md#the-passes) |

## Where the code is

- `src/engine/system/particle/` holds the system: `particle_system.h` makes, moves and removes particles.
- `src/engine/ecs/component/effect/particle_emitter.h` is the component, with a comment on each choice.
- `src/engine/core/frame/live_particles.h` holds the live particles that the system hands to the renderer.
- `src/backend/opengl/pass/scene/gl_particle_pass.h` draws them.
