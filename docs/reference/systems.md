# Systems

Every system, in the order a frame runs them. A frame runs the stages below from first to last, and a stage runs its systems one after another. Look here to see what runs before your code and after it.

<!-- Made from the code by tests/docs/reference.py. Do not edit this page: change the code it reads, then run the script again. -->

A system runs on each tick of the simulation, on each frame that is drawn, or both. One with neither only answers events. One that is replayed runs again when a client corrects a tick. The last column but one is the first sentence of the system's own comment.

## Input

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `CanvasToggleSystem` | frame |  | all | Opens and closes canvases by their actions: while a menu shows, the one on top closes on its toggleAction or backAction, and otherwise a canvas's toggleAction shows or hides it. | `src/engine/system/ui/canvas_toggle_system.h` |
| `CameraControllerSystem` | frame |  | the editor | The editor's own view of the scene, and the fly controls that move it. | `src/editor/view/camera_controller_system.h` |

## Simulation

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `SplashSystem` | frame |  | those that draw | Shows the engine's ident at startup, then the game's logos (Project::splash), over black. | `src/engine/system/splash/splash_system.h` |
| `LoadingSystem` | frame |  | those that draw | Shows the loading screen from the frame a scene is asked for until the world is ready, then fades it out. | `src/engine/system/loading/loading_system.h` |
| `AsyncLoaderSystem` | frame |  | all | Finalizes the asset loads that the AsyncLoadQueue has completed, once a frame. | `src/engine/system/async_loader/async_loader_system.h` |
| `WeatherSystem` | tick and frame | yes | all | Works out the scene's weather as Scene::state<WeatherData>: it glides to what Environment::weather asks for. | `src/engine/system/weather/weather_system.h` |
| `WaterSystem` | tick and frame | yes | all | Builds the scene's water and its waves as Scene::state<WaterData>, and makes bodies float. | `src/engine/system/water/water_system.h` |
| `BehaviorSystem` | tick and frame | yes | all | Runs the behaviors in every ScriptComponent, from onStart to onDestroy. | `src/engine/system/script/behavior_system.h` |
| `AnimationSystem` | tick |  | all | Plays every Animation on what this end simulates (NetSession::simulates): it writes the pose into the entity's local Transform. | `src/engine/system/animation/animation_system.h` |
| `SkeletalAnimationSystem` | tick and frame |  | all | Moves every Animator's clips on, poses its rig and publishes the poses as FrameProducts::poses. | `src/engine/system/animation/skeletal_animation_system.h` |
| `RagdollSystem` | tick |  | all | Places the bodies of an inactive ragdoll on the animated pose, and lets the physics move those of an active one. | `src/engine/system/physics/ragdoll_system.h` |
| `PhysicsSystem` | tick | yes | all | Gives the scene's bodies and joints to vkmPhysics on each tick, and writes the result back. | `src/engine/system/physics/physics_system.h` |
| `CharacterControllerSystem` | tick | yes | all | Steers every CharacterController's body as its moveInput asks, works out what the character stands on, moves its CharacterEye with its stance, and says when one lands (LandingEvent). | `src/engine/system/physics/character_controller_system.h` |
| `FootstepSystem` | frame |  | all | Plays the ground under every character with Footsteps, at the AnimationEvents of its rig's footstep markers and at its LandingEvents. | `src/engine/system/audio/footstep_system.h` |
| `SkySystem` | frame |  | all | Makes the scene's key light (findKeyLight) shine from the Environment's sun by day, and from its moon at night. | `src/engine/system/sky/sky_system.h` |
| `FollowCameraSystem` | frame |  | all | Places every camera that has a FollowCamera behind its target, in each frame in which the simulation moves. | `src/engine/system/camera/follow_camera_system.h` |
| `BenchSystem` | frame |  | the runtime, on a bench | Runs `vkm_runtime --bench`: it measures every view in every tier, reports which are within their budget, and ends the session. | `app/runtime/bench_system.h` |

## Transform

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `BoneSocketSystem` | tick and frame |  | all | Places every entity with a BoneSocket on its bone, from the latest poses. | `src/engine/system/animation/bone_socket_system.h` |
| `HierarchySystem` | frame |  | all | Works out the world matrix of every entity in a hierarchy (WorldTransform), and which entities are hidden (HiddenSet). | `src/engine/system/hierarchy/hierarchy_system.h` |
| `TerrainSystem` | frame |  | those that draw | Makes each Terrain's chunk meshes, weight map, layered material and plants from its asset, and publishes them as FrameProducts::terrain. | `src/engine/system/terrain/terrain_system.h` |
| `UISystem` | frame |  | all | Lays out the UI, builds the frame's list of 2D shapes to draw, and handles the pointer, the text fields and the settings. | `src/engine/system/ui/ui_system.h` |
| `AudioSystem` | frame |  | all | Plays the AudioSource components and the scene's weather as the AudioListener hears them. | `src/engine/system/audio/audio_system.h` |
| `ParticleSystem` | frame |  | all | Simulates the particles of every ParticleEmitter, on the CPU and in world space. | `src/engine/system/particle/particle_system.h` |

## Visibility

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `VisibilitySystem` | frame |  | those that draw | Lists every drawable object of the frame and which of them the camera sees, on FrameProducts::visibility. | `src/engine/system/visibility/visibility_system.h` |

## Render

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `DebugViewSystem` | frame |  | those that draw | Draws shapes for the scene's components with DebugDraw, for each category that is shown. | `src/engine/system/debug_view/debug_view_system.h` |
| `RenderSystem` | frame |  | all | Builds the RenderView each frame from Visibility's product and hands it to the backend it owns. | `src/engine/system/render/render_system.h` |

## Editor

| System | Runs each | Replayed | Programs | What it does | Header |
|---|---|---|---|---|---|
| `EditorSystem` | frame |  | the editor | The System that is the editor. | `src/editor/chrome/editor_system.h` |
