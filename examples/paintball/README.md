# Paintball

A paintball field out in the country, first person, for two to four players online: brick bunkers and a ruin, tire walls, cable spools, barricades, ditches to crouch along, dugouts under clear roofs and decks to climb, and netting, years of paint on all of it, in the low sun of a late afternoon. Each player shoots their own paint. Ten hits put a player out for three seconds, and the last of them is a point for whoever shot it. When the time is up, the most points win the round. Offline it is a practice range for one.

```sh
vkm new yard -t paintball   # your own copy of the example
cd yard
vkm run --players 2         # a server and two players, on this machine
vkm run                     # or alone: practice, or host and join from the menu
vkm edit                    # or open it in the editor
```

In the engine's source tree, `./tools/vkm run examples/paintball --players 2` plays it where it is. Across machines, [running one](../../docs/net/using.md#running-one) has the commands.

## Playing it

W A S D walk, Left Shift held runs, Left Ctrl or C held crouches, Z lies prone, Space jumps, and the mouse looks. The left button fires, the right button held aims, and R reloads. 1 to 4 pick red, blue, green or yellow, Tab held shows the scores, and Escape pauses, and goes back from a menu.

- **The marker** holds 30 balls in its loader and 300 more in its pods. They are real in the loader you see: they heap, roll and settle as you move, a shot takes one at the neck and the rest sink, and a reload pours a pod in at the lid. R, or a pull on an empty hopper, reloads in 1.6 seconds. The count at the bottom right turns red once a quarter of the hopper is left. The pod box in the middle of the yard fills the pods again, and is empty for 20 seconds after.
- **A ball** leaves at 85 m/s and falls as it flies: at 40 m it drops about a meter, so a long shot goes high and a runner is led. It is not accurate: running, and more so jumping, spreads it; crouching and aiming close it, and lying prone most.
- **Walking** is silent, a crouch is soft, and running is heard. **Crouching** lowers you behind cover, and others see you crouch.
- **A slide**: Crouch at a run drops you low and fast, and the ground slows you over about 4 meters; hold Crouch to stay down, or let go to stand. The next slide waits a second after one ends, and you fire in one as you do running.
- **Prone**, you crawl, slowly and silently, low enough to lie behind the lowest cover. Z, Space or Crouch gets you up, to a crouch under a roof too low to stand. Getting down or up takes 0.6 seconds. Then, and while you crawl, the marker is lowered and does not fire; lying still, you fire with the tightest spread.
- **Aiming** narrows the view to three quarters and slows the look alike, and brings the marker to the middle.
- **Hit**, you see a splash of the shooter's paint on the side the ball came from, and at the bottom left how many hits you have left. The tenth puts you out for 3 seconds with a hand up, and you see who did it. You come back in clean, at the spawn point farthest from everyone, with ten hits left and a full marker, and nobody can hit you for 2 seconds or until you fire. So the paint on a player shows the hits they have taken.
- **A round** counts down 3, 2, 1, GO, and lasts 4 minutes. Each time you put a player out, with the last hit, you score a point. The most points win, and a tie wins nobody. The scoreboard then shows the winner, and the yard starts again. Your rounds won are kept while you stay.
- **HOST** starts the game's own server beside the game and joins it. **JOIN** asks for an address; Enter joins it.
- **PRACTICE**, offline, raises 20 targets in turn over 60 seconds, always in the same order, along a run round the yard: through one ditch, up a deck, past the other ditch and up the other deck. Knock down as many as you can; your best is kept.

SETTINGS has a tab for each kind: GAME, the field of view, the crosshair, the mouse's speed and the inverted look; CONTROLS, which rebinds every action but the menu's; VIDEO, the window, the render scale, vsync, the frame cap and SHOW STATS, the frame rate and its lows, each frame's work, the latency, the ping and the loss, one a line in the HUD's corner; GRAPHICS, the quality and each option it sets; and SOUND, the volumes: the whole game's, the music's and the effects'. Beside the page, a line says what the row under the pointer does.

The game is written once for every end: the same behaviors run on the server and on each player's machine, and ask which end they are on before they act. This page walks through all of `src/`, in the order you would write it. [Networking](../../docs/net/using.md) is the reference.

## The project

`project.json` lists the actions, the scene the game opens on, and how many play. The code reads actions by name, never keys, so CONTROLS can rebind them:

<!-- snippet: project.json -->
```json
"Aim": [
  "Right mouse"
],
"Crouch": [
  "Left Ctrl",
  "C"
],
```

A server takes no more than `maxPlayers`, 4, and a player joins only a server that runs the same game as theirs: the same `version`, the same actions and the same yard.

`src/module.cpp` holds the module's entry, `VKM_GAME_MODULE()`, and one more: `vkmSetupNetwork`, which says what a player is and what of theirs the wire carries. A project without it plays alone, and `vkm_server` refuses to serve it. Each behavior registers itself through its `VKM_BEHAVIOR` block.

More in [the handshake](../../docs/net/using.md#the-handshake) and [the gameplay module](../../docs/script/using.md#the-gameplay-module).

## The yard

`scenes/yard.json` holds the field: its walls and netting, the cover, the four spawn bunkers and their spawn points (the children of `Spawn Points`), the range's 20 targets, the staging area outside the net, and the fields, woods and road round it, a `Terrain` whose trees and shrubs are its plants. The paint of rounds past is decals. It holds the camera and the round's `Match` too. The targets, the pod box and the screens are instances of their prefabs. The scenery is static, so every end reads it from the same file and none of it is sent. The scene holds no player: each is spawned as they join, and offline the one player is spawned the same way.

The cover is laid out the same in both halves, the one turned half round, so spawns across the yard from each other meet the same field. Each half has a ditch dug into the ground, an L with a stair at each end and one out of its corner toward the middle, deep enough that a player crouched in it is out of sight; a dugout under the ground, a boarded passage with a stair at each end and a room between them under a roof of clear acrylic on joists, which players above walk on and see into, lit by a lamp on its wall; a timber deck with a parapet, which a player standing on it sees over the low cover from, its stair along its side up to a landing, its foot about as far from each of the two spawns beside it; two road barriers in a wedge before a bunker; a brick ruin with a window; and barricades set at an angle, each covering one way and open to another. Lines of fire cross the yard at every height, from the ditches' floor to the decks, and none of them looks into a spawn.

The camera is a `FollowCamera` at no distance, so it looks out from its target. It has none in the file: each end points it at its own player's eye. Its `Camera` draws at the player's field of view (`takesPlayerFov`):

<!-- snippet: scenes/yard.json -->
```json
"Camera": {
  "active": true,
  "aspect": 0.0,
  "fovY": 1.22173,
  "orthoHeight": 10.0,
  "projection": "Perspective",
  "takesPlayerFov": true,
  "viewmodelFovY": 0.959931,
  "zFar": 300.0,
  "zNear": 0.05
},
"FollowCamera": {
  "distance": 0.0,
  "glide": 0.0,
  "height": 0.0,
  "lookAction": "",
  "maxPitch": 1.48353,
  "minPitch": -1.48353,
  "sensitivity": 0.0025,
  "target": 0
},
```

A player is `prefabs/player.json`: a `CharacterController` carrying the `Runner` and `Marker` behaviors, an `Eye` that the camera looks from and balls start at, and a body with its rig, its outfit, each part but the mask with an `Outline`, and the marker in its hands. Its controller has crouching, lying prone and sliding turned on (`canCrouch`, `canGoProne`, `canSlide`) and shoves off (`canBeShoved`), so that a bump from another player never takes a character from its player. Its body falls 1.7 times as fast as a ball (`gravityScale`), so a jump a meter high is over in 0.7 seconds. It crouches to `crouchHeight` and lies to `proneHeight`, and its `Animator` has a clip for each speed and stance: idle, walk and jog standing, idle and walk crouched, still and crawling prone.

More in [what does not replicate](../../docs/net/using.md#what-does-not-replicate), [cameras](../../docs/render/using.md#cameras), [prefabs](../../docs/io/using.md#prefabs), [the character controller](../../docs/physics/using.md#the-character-controller) and [terrain](../../docs/terrain.md).

## Who a player is

`vkmSetupNetwork` names the six components the wire carries beyond a player's pose, and the spawn:

<!-- snippet: src/module.cpp -->
```cpp
NetSchema::replicate<Paintball::Player>();
NetSchema::replicate<Paintball::Ammo>(NetSchema::Predicted);
NetSchema::replicate<Paintball::Shots>();
NetSchema::replicate<Paintball::Round>();
NetSchema::replicate<Paintball::Pickup>();
NetSchema::replicate<Paintball::Moves>(NetSchema::Predicted);
```

On a join the spawn takes the spawn point farthest from every player already in the yard (`farthestSpawn`, `src/paint.h`), builds the player prefab there for every end (`players.instantiateShared`), and gives it its `Player` and its `Shots`. A null id refuses the join, as a yard with no spawn point would:

<!-- snippet: src/module.cpp -->
```cpp
[&players](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
    const std::optional<Transform> at = Paintball::farthestSpawn(scene);
    const EntityId player = at ? players.instantiateShared(scene, resources, PLAYER, *at) : EntityId{};
    if (!player) return player;
    const Paintball::Kept kept = players.carried<Paintball::Roster>()[id];
    Paintball::Player joined;
    joined.paint     = kept.paint;
    joined.roundWins = kept.roundWins;
    // The paint they had last round unless another player shoots it, else the first nobody shoots.
    for (const Paintball::PaintColor paint : Paintball::PAINTS) {
        if (Paintball::isWorn(scene, joined.paint)) joined.paint = paint;
    }
    scene.add(player, joined);
    scene.add(player, Paintball::Shots{});
    return player;
},
```

Offline the same spawn seats the one player at this end, so the practice range is this code too. A round's restart spawns every player anew, so right before it the server writes what outlives it into its `Roster`, which the session carries from world to world (`carried<T>()`, in a behavior too): each player's paint and rounds won, by their number (`playerOf`). There are as many paints as seats. When a player leaves, the second callback forgets them and destroys their entity.

More in [what a player is](../../docs/net/using.md#what-a-player-is) and [spawning](../../docs/net/using.md#spawning).

## The state on the wire

The components are plain structs, reflected like any other. Only the server writes `Player`, and every end reads it for the HUD, the scoreboard, the outline and the hand up of a player who is out:

<!-- snippet: src/paint.h -->
```cpp
struct Player {
    PaintColor  paint     = PaintColor::Red;
    PlayerState state     = PlayerState::Playing;
    double      stateEnds = 0.0;
    PaintColor  paintedBy = PaintColor::Red;
    uint32_t    points    = 0;
    uint32_t    hits      = 0;
    uint32_t    taken     = 0;
    uint32_t    outs      = 0;
    uint32_t    roundWins = 0;
};
```

It holds the causes, and every end works out the rest: the best of the others, the hits a player has left, the feed of who put whom out. Nothing that can be worked out is sent. `Shots` counts a player's balls and keeps the latest four as they left, so every end can fly each one, and the latest four strikes on a player, as the server judged them. `Round` (`src/match.h`) is the round's phase, when it ends, and who won it, which no end could work out once a player has left. `Pickup` (`src/pod_box.h`) is when the pod box is ready again, and `Moves` (`src/runner.h`) when a player may slide again and when they have got down or up.

More in [what replicates](../../docs/net/using.md#what-replicates).

## Running

`Runner` (`src/runner.h`) moves a player. It runs at every end and moves the body only where `isSimulated()` says this end does: on the server for every player, and on a player's own machine for theirs, predicted at once. In `onFixedUpdate` it reads the tick's command, whose `view` is where the player looked as they pressed, and faces the body that way, level. Out, or before GO, it stands still:

<!-- snippet: src/runner.cpp -->
```cpp
const bool free = (!player || player->state != PlayerState::Out) && (!match || match->live());
const float speed = inStance(walk->stance, held("Run") ? runSpeed : walkSpeed, crouchSpeed, crawlSpeed);
// Crouch pressed at a run slides, unless the run was let go of already. Prone toggles: Prone lies down, and Prone, Jump or Crouch gets up.
const glm::vec3 way    = alongView(axis("Move/Right"), axis("Move/Forward"));
const glm::vec3 moving = body->linearVelocity - walk->groundVelocity;
const bool upright = walk->stance == Stance::Standing;
const bool running = held("Run") && upright && way != glm::vec3(0.0f) && glm::length(glm::vec2(moving.x, moving.z)) > walkSpeed;
const bool rise = pressed("Prone") || pressed("Jump") || pressed("Crouch");
const bool lying = prone ? !rise : pressed("Prone");
const Stance wanted = lying ? Stance::Prone : held("Crouch") ? Stance::Crouched : Stance::Standing;
walk->wantedStance   = free ? wanted : Stance::Standing;
walk->slideRequested = free && running && pressed("Crouch") && now >= moves->slideReady;
walk->moveInput      = way * (free ? speed : 0.0f);
walk->jumpRequested  = free && pressed("Jump") && !prone;
get<Transform>().rotation = level(command().view);
```

On the server `axis`, `held` and `pressed` read the command the player sent, so the server moves each player as they asked. `wantedStance` asks the controller for a stance, and `stance` says how it holds itself, lower while a roof leaves no room to rise; `inStance` picks the speed for it. The toggle reads `prone`, this tick's `stance`, which the prediction rolls back with the body, so a replayed tick toggles as the first did. `slideRequested` asks for a slide, which the controller starts only on the ground and crouched, at its `slideSpeed`; the ground's grip slows it, steering turns it a little, and it ends once it is no faster than the walk asked, or as Crouch is let go. `Moves`, predicted like `Ammo`, holds the next slide back a second from a slide's end, and says when the body has got down or up. Each tick the eye eases to the height of the stance, standing, crouched, in a slide or prone, and getting down or up it takes `proneTime`, as the body does. `Moves` keeps that height, so a shot leaves from it at every end, whatever its frame rate, and a frame draws the eye carried on from the last tick as the next would carry it, as the engine draws a body. Prone, only the head and shoulders are in the capsule: the legs reach back out of it, so a ball strikes the capsule, and the legs can pass into a wall behind.

Every end poses the body by the speed it moves at, which for the others is the server's, and by its stance, so they run, slide, crouch and crawl as they are seen to. `overlayPose` lays the hold clip's arms over every clip but the prone ones and those of a player who is out, which hold the marker their own way. It fades with the clips, so the arms never snap. The last hit throws the body back once, and when the `Animator` says that this clip has `ended`, the body stands with a hand up until it is back in:

<!-- snippet: src/runner.cpp -->
```cpp
overlayPose(bare ? AnimationClipHandle{} : AnimationClipHandle{hold}, fade);
if (struck)              playAnimation(putOut, fade, AnimationEnd::Hold);
else if (out)            playAnimation(handUp, fade);
else if (walk.sliding()) playAnimation(slide, fade, AnimationEnd::Hold);
else if (walk.airborne)  playAnimation(fall, fade);
else                     playBySpeed(walk.measuredSpeed, walk.stance, fade);
```

The run and crouch clips mark each footstep, and the walk and the crawl none, so they are silent. The prefab's `Footsteps` play the ground underfoot at each marker and as the player lands, at every end: the yard's `Terrain` names a `GroundSound` for each painted layer, grass, gravel, dirt and asphalt, and the walls, the cover and the rest that is built carry one on the entity they hang from. The stance and the coast travel with the controller, so every end hears a player slide (`sliding()`).

More in [the five questions](../../docs/net/using.md#the-five-questions), [input on the tick](../../docs/input.md#on-the-tick), [choosing a clip by speed](../../docs/animation/using.md#choosing-a-clip-by-speed), [laying a pose over the clips](../../docs/animation/using.md#laying-a-pose-over-the-clips) and [footsteps](../../docs/audio/using.md#footsteps).

## The view

Only a player's own end gives them the camera. Once `isMine()`, the camera follows the `Eye` and starts out looking the way the spawn point faces, the body's meshes are kept out of the eye but still cast their shadow, the marker in view is built under the camera, and the cursor is captured for mouse-look. All of it happens in `onUpdate`, as a tick that runs again would take back the marker:

<!-- snippet: src/runner.cpp -->
```cpp
follow->target = m_eye;
forEachPartWith<Mesh>([](EntityId, Mesh& mesh) { mesh.seenBy = SeenBy::AllButEye; });
instantiate(view, Transform{}, lens);
```

`prefabs/view_model.json` is the arms in the player's jersey and the marker, drawn as the viewmodel: at the camera's own `viewmodelFovY`, over the world, never into a wall. `ViewModel` (`src/view_model.h`) plays the arms' clips, striding at the player's speed, reloading, and a hand up while out. On top it leaves the marker a share of each turn of the look behind, never more than `swayMost`, which keeps it off the crosshair, and kicks it at a shot. `Loader` (`src/loader.h`) keeps the loader as full of balls as the hopper is, and moves them itself: each step lets them fall and feel the marker's motion, then pushes apart those that overlap and back in those that left the shell. They are all one size in one smooth shell, the hull of three spheres, so they cost far less than as many bodies in the physics, and nothing else ever touches them. A shot takes the lowest, at the neck. A reload opens the lid and pours balls in from the arms' `pour` marker, as the pod tips. Aiming narrows the camera by its `zoom`, which slows the look alike, and turns the arms to the middle; while the marker cannot fire (`Marker::steady`), they lower it instead:

<!-- snippet: src/view_model.cpp -->
```cpp
const float closing = Math::damp(std::log(10.0f) / AIM_TIME, dt);
m_aim     = glm::mix(m_aim, held("Aim") && !out && !reloading && !lowered ? 1.0f : 0.0f, closing);
m_lowered = glm::mix(m_lowered, lowered ? 1.0f : 0.0f, closing);
if (Camera* lens = tryGet<Camera>(camera())) lens->zoom = glm::mix(1.0f, aimZoom, m_aim);
```

More in [what a mesh promises](../../docs/render/using.md#what-a-mesh-promises), [the viewmodel](../../docs/render/using.md#the-viewmodel) and [cameras](../../docs/render/using.md#cameras).

## Choosing a paint

A paint is chosen once, so it is a message rather than input held from tick to tick. The player's own end sends an `AskPaint` (`src/paint.h`), a struct that holds the paint, as its key is pressed, or its button in the pause menu; each paint's action is `Paint/` and the paint's name:

<!-- snippet: src/runner.cpp -->
```cpp
for (const PaintColor paint : PAINTS) {
    if (!isMine() || !pressed(std::string("Paint/") + Reflect::enumName(paint))) continue;
    playSound(click);
    net().send(AskPaint{paint});
}
```

The server hears it as a `PlayerMessageEvent`. `as<AskPaint>()` gives nothing for a message that is no whole `AskPaint` or names no paint, whatever a player's program sent, and the paint is taken unless another player shoots it. Offline the message comes back to this end, so one handler serves both. Messages only go up, so the answer comes back in the replicated `Player`:

<!-- snippet: src/runner.cpp -->
```cpp
const auto asked = said.as<AskPaint>();
Player* player   = tryGet<Player>();
if (!asked || said.entity != entity() || !player || isWorn(scene(), asked->paint)) return;
player->paint = asked->paint;
```

More in [messages](../../docs/net/using.md#messages).

## The paint in the marker

`Marker` (`src/marker.h`) fires on the tick's `Fire`. The ball must leave at once, so the player's own end runs the trigger too, and the paint it takes. That is `Ammo`, which the module made predicted:

<!-- snippet: src/paint.h -->
```cpp
struct Ammo {
    int    hopper     = 0;
    int    pods       = 0;
    double reloadEnds = 0.0;
    double nextShot   = 0.0;
};
```

The hopper holds `hopperHolds` balls and the pods `podsHold`. Both are fields of the Marker on the player, `prefabs/player.json`, so you change them in the editor.

The player's machine keeps its own count, and when the server's differs, as when the pod box fills the pods, a return in fills the marker, or the server had put the player out before a shot they fired, it takes the server's and runs the ticks since again from there. For that the Marker changes `Ammo` only in fixed ticks, from the command and from the clock, and every end gives it, so the first snapshot finds it there (`fill()` in `onStart`). A reload ends by `worldTime()`, which in a predicted tick is the time at which the server runs that tick's command, so both ends end it on the same tick. Going out drops a reload, and so does the round's end. Nor does the marker fire while the body gets down or up or crawls (`steady()`), which both ends predict alike:

<!-- snippet: src/marker.cpp -->
```cpp
const bool ready = steady() && ammo->reloadEnds == 0.0 && now >= ammo->nextShot;
if (pressed("Fire") && ready && ammo->hopper > 0) {
    --ammo->hopper;
    ammo->nextShot = now + 1.0 / rate;
    fire();
} else if (pressed("Fire") && ready) {
    if (isMine()) playSound(dry);
    startReload(*ammo, now);
}
```

More in [predicted state](../../docs/net/using.md#predicted-state).

## The server's judgment

A press sends a ball off, and what it hits is settled as it flies: it strikes what is in its way when it gets there. So a runner is led, and whoever is behind cover by then is not hit. The Marker only fires it, at its player's own end and at the server, and each of the two flies a `Ball` (`src/ball.h`) of its own from there:

<!-- snippet: src/marker.cpp -->
```cpp
// A tick that is run again takes its round again, and its ball is in the air already.
if (isReplaying()) return;
Runner* runner = findBehavior<Runner>(entity());
const Shot fired{runner ? runner->eyeAtTick() : worldPosition(findPart(EYE)), aim() * speed};
fly(fired, isAuthority() ? count(fired) : 0);
// Its player sees and hears a press at once, at their own end.
if (!isMine()) return;
```

A player's machine replays its recent ticks when the server corrects it. A replayed shot takes its round again and stops there: its ball left in the live tick.

The spread must fly the same arc at both ends, or the shooter would see a ball land where the server's did not. So it is drawn from the world's tick (`worldTick`) and the player's number (`playerOf`), which both ends know, and widened by what both ends predict, the speed, the air, the stance and the aim:

<!-- snippet: src/marker.cpp -->
```cpp
Math::Rng   draw(worldTick(), net().playerOf(entity()));
const float turn = draw.nextFloat(0.0f, glm::two_pi<float>());
const float off  = glm::radians(cone) * std::sqrt(draw.nextFloat());
```

In each tick the `Ball` casts one more stretch of its arc, the one that the next frames draw, so what it strikes is known before it is shown there. A strike is the server's to judge, but the shooter aimed at what their screen showed, a moment behind the server. So for each cast the server moves every other player to where the shooter saw them in that tick, and back as `rewound` ends at the closing brace. At the shooter's own end and offline, `Rewind` does nothing, as the others stand there where the shooter sees them:

<!-- snippet: src/ball.cpp -->
```cpp
const NetSession::Rewind rewound = net().rewind(m_shooter);
const std::optional<RayHit> hit  = raycast(scene(), from, way, glm::length(way), filter);
if (!hit) return;
```

The strike keeps its point in the frame of what the ball struck, so every end lays the paint where it struck a player, wherever they have run since. A ball on a player who is out, or back in and protected, does not count, and lays no paint, by a zero normal. Both ends that judge say so, so the shooter's own end shows none either:

<!-- snippet: src/ball.cpp -->
```cpp
const bool paints  = !has<Player>(m_strike->struck) || (match && match->counts(m_strike->struck));
if (!paints) m_strike->normal = glm::vec3(0.0f);
```

Then the server counts it. A strike on a player goes first in the shooter's `Shots`, and the oldest past `KEPT` drops off. One on the scenery is not sent, as every end finds it by itself:

<!-- snippet: src/ball.cpp -->
```cpp
if (Match* match = findInScene<Match>()) match->paint(m_strike->struck, m_shooter);
if (get<Rigidbody>(m_strike->struck).motion == Vkm::Physics::Motion::Dynamic) {
    Shots::keep(get<Shots>(m_shooter).strikes, *m_strike);
}
events().emit(*m_strike);
```

`Match` counts a hit on a player in play. The last of `hitsToOut` puts the player out, and is a point for the shooter:

<!-- snippet: src/match.cpp -->
```cpp
++struck.taken;
++scorer.hits;
struck.paintedBy = scorer.paint;
if (struck.taken < static_cast<uint32_t>(hitsToOut)) return;
++scorer.points;
++struck.outs;
struck.state     = PlayerState::Out;
struck.stateEnds = worldTime() + outSeconds;
```

The server also emits the `Strike` as an event. Offline this end does, and the practice range listens for it.

More in [lag compensation](../../docs/net/using.md#lag-compensation), [queries](../../docs/physics/using.md#queries) and [events](../../docs/physics/using.md#events).

## Showing a shot

The shooter's end and the server flew the ball at the press. Every other end flies each ball as the server's count of `Shots` rises. A `CountWatch` says by how many, and never for the first count it sees, so a player who joins mid-round is not shown every shot before them:

<!-- snippet: src/marker.cpp -->
```cpp
const uint32_t fired = shots ? std::min(m_shots.rise(shots->count), static_cast<uint32_t>(shots->latest.size())) : 0;
for (uint32_t back = fired; back > 0 && !isSimulated(); --back) {
    playSound(shot, 1.0f, SHOT_SPREAD);
    fly(shots->latest[back - 1], shots->count - back + 1);
}
```

It is the same `Ball` at every end. But these ends, which do not simulate the shooter (`isSimulated`), show the players a little elsewhere than the shooter's did, so there the ball casts against the scenery alone, and hears of a strike on a player from the server's `Shots`, by its number. They show the ball a tick later than they could, so that the word is there before the ball. Each frame draws a ball where the clock is between two ticks, so its steps are as even as the frames:

<!-- snippet: src/ball.cpp -->
```cpp
const float behind = clock().fixedStep() * (isSimulated(m_shooter) ? 1.0f : 2.0f);
const float age    = std::max(0.0f, m_judged - behind + clock().secondsPastTick());
```

A ball is `prefabs/ball.json`, a short trail of particles that `Ball` moves along the arc. It is shown leaving the marker this end draws, the one in view at the shooter's end and the one in the hands elsewhere, and comes onto the true arc, which starts at the eye, within `settle` seconds. It whooshes for a player it passes close by. Where it lands it lays `prefabs/splat.json`, a white paint `Decal`, a burst and a sound, tinted the shooter's paint. It is an effect, so each end builds its own (`instantiateOn`, not shared), which on a player rides with them, lays only on what moves, and goes as they come back in:

<!-- snippet: src/ball.cpp -->
```cpp
const EntityId splatted = instantiateOn(splat, m_strike->struck, point, glm::mat3(frame) * m_strike->normal);
keepNewest(splatted, SPLATS);

if (Decal* stain = tryGet<Decal>(findPartWith<Decal>(splatted))) stain->color = glm::vec3(m_paint);
```

An end keeps `SPLATS` of them, 3,000: one more takes the oldest away (`keepNewest`). A player struck whom this end does not hold has nowhere to wear the paint, and lays none. Each player's jersey and outline are set to their paint every frame, the outline dimmed while out and pulsing white while protected.

More in [what replicates](../../docs/net/using.md#what-replicates), [decals](../../docs/render/using.md#decals), [particles](../../docs/particle.md), [outlines](../../docs/render/using.md#outlines) and [behavior](../../docs/script/using.md#behavior).

## The round

`Match` (`src/match.h`) rides an entity of its own in the yard, and its fields are the rules, which the editor changes: the hits that put a player out, how long a round lasts, and the rest. The server runs it, and writes the `Round` on its entity: counting down, in play, or won, and when that phase ends, in world time. Every end reads the round off it, so players may move and fire only once GO has passed, and a predicted tick finds GO when the server does:

<!-- snippet: src/match.cpp -->
```cpp
bool Match::live() const {
    const Round* round = tryGet<Round>();
    if (!round) return true;
    const bool over = worldTime() >= round->ends;
    return round->phase == Phase::Countdown ? over : round->phase == Phase::Play && !over;
}
```

Every end beeps the countdown and blows the whistles from it too, with no place in the world (`playFlatSound`). The server moves the phase on: from the countdown to play, to won when the time is up, and `wonPause` seconds later it restarts the scene, which spawns every player anew from the `Roster`. A round ends by the clock alone, so a predicted tick finds its end, too, when the server does.

The hit that puts a player out stops them where they stand. Their own end learns of it a round trip later, as a correction. Back in, the server teleports them to the spawn point farthest from the others:

<!-- snippet: src/match.cpp -->
```cpp
if (const std::optional<Transform> at = farthestSpawn(scene(), id)) teleport(id, *at);
```

The body stands still there, every end draws the move as a cut, and at the player's own end the view turns the way the spawn point looks.

More in [putting it somewhere else](../../docs/recipes/moving-and-acting.md#put-it-somewhere-else), [predicted state](../../docs/net/using.md#predicted-state), [changing scene](../../docs/net/using.md#changing-scene) and [a sound with no entity](../../docs/audio/using.md#a-sound-with-no-entity).

## The pod box

The pod box is `prefabs/pod_box.json`, one instance in the middle of the yard. Its `Zone` is a trigger. `PodBox` (`src/pod_box.h`) acts on a touch only at the authority, and asks at each one, as hosting or joining from the menu keeps the world. So the server fills a player's pods and writes when the box is ready again; the player's own end takes the new count as a correction of its predicted `Ammo`:

<!-- snippet: src/pod_box.cpp -->
```cpp
if (them->state == PlayerState::Out || ammo->pods >= marker->podsHold || now < pickup.ready) return;
ammo->pods   = marker->podsHold;
pickup.ready = now + refill;
++pickup.taken;
```

Every end shows the pods on its lid while it is ready, by `worldTime()`, and plays the take as `taken` rises. The authority gives the box its `Pickup` once the yard plays, not in `onStart`, which also runs offline, behind the main menu. An end that joins from there would then take the server's count for a rise, and play a take from before it came.

More in [events](../../docs/physics/using.md#events).

## The practice range

`Range` (`src/range.h`) runs offline, where this end emits each `Strike`. Each target is a board on hinges whose `Animation` swings it up, holds it and lets it fall. A run raises them in turn, the first a slot in, as the run starts in the spawn bunker. A ball that strikes a standing board, as its `Strike` says, knocks it down:

<!-- snippet: src/range.cpp -->
```cpp
if (!m_running || std::find(m_boards.begin(), m_boards.end(), ball.struck) == m_boards.end()) return;
Animation& swing = get<Animation>(ball.struck);
if (!standing(swing)) return;
swing.time = fallStart(swing);
```

The end of the swing is the fall, so knocking one down sets its `Animation::time` to where that starts. The best run is kept in the player's own file (`readOwnFile`, `writeOwnFile`), a reflected record that a missing or damaged file reads as none.

More in [keyframe tracks](../../docs/animation/using.md#keyframe-tracks) and [a game's own files](../../docs/io/using.md#a-games-own-files).

## The HUD

The HUD is a canvas of `prefabs/screens.json`. At the top are your score, the round's clock and the best of the others, each score in its player's paint, and under the last the feed of who put whom out. The crosshair is in your paint, and a × shows over it as a ball of yours counts. At the foot are the hits and the paint you have left, each a number over a bar; the paint's bar fills as you reload. A splash of the shooter's paint shows the side a ball came from, and PROTECTED that nobody can hit you. The countdown and the out screen stand in the middle.

`Hud` (`src/hud.h`) finds this end's player by `net().localEntity()` and reads their replicated `Player` and `Ammo` and the `Round` every frame, so every end shows the same round. A server seats no player, so it shows nothing. The scoreboard stands in for all of it while Scores is held, and by itself once a round is over:

<!-- snippet: src/hud.cpp -->
```cpp
const bool won    = round && round->phase == Phase::Won;
const bool scores = round && mine && marker && !net().isOffline() && (won || held("Scores"));
setHidden(findPart("Scores"), !scores);
setHidden(findPart("Game"), scores);
```

The feed is worked out at each end: a `CountWatch` on each player's `outs` says when they went out, and `paintedBy` whose ball it was. Each line ends at the edge: the words before the last name are placed by how wide that name is drawn (`measureText`). Offline the score shows the targets down, and the clock the time the run has left. The best is a part of its own, which shows only then, and the hits left are hidden. The paints are linear in the world, and the UI blends in display space, so the HUD converts each one (`shownColor`). It has no panels: its words are shadowed, over a faint shade at the top and the foot, so they read over the sky.

More in [the component model](../../docs/ui/using.md#the-component-model) and [text](../../docs/ui/using.md#text).

## The menus

`Menus` (`src/menus.h`) answers the main menu, the pause menu, settings and the screen that says why a game was lost or refused. Every screen but the HUD is a canvas that pauses the yard offline, frees the cursor and hides the HUD while it shows (`pausesGame`). Settings opens over the menu it came from, and goes back to it on BACK or Escape (`openMenu`, `backAction`).

HOST starts the game's own server beside the game and joins it. JOIN shows a text field, and Enter submits it; the address is a name or numbers, with the project's port where it names none, and the lookup never holds the frame:

<!-- snippet: src/menus.cpp -->
```cpp
onSubmit(findPart(home, "Address"), [this, home](const std::string& address) {
    const bool joining = net().connect(address);
    setText(findPart(home, "Join Note"), joining ? "JOINING " + address : whyGone(net()));
});
```

Online the yard is the server's, so the main menu hides itself as the game joins. The pause menu's LEAVE loads the yard again, offline and under the main menu. Offline, RESTART stands in QUIT's place and starts the run over. Menus shows the one that fits, and the card in the pause menu's corner shows the run so far, or the round. The title is PAUSED, or online MENU, as the yard plays on under it. A run that ends opens the pause menu, with the targets it knocked down as the title. A session that ends shows why: the server gone, the yard full, another version, or the engine's words for any other refusal (`whyGone`), which the text draws in capitals (`UIText::capitals`), as the HUD draws the paints' names and the keys. PRACTICE calls off a game that is still being joined (`close`), which would take its targets into the yard.

The settings screen needs no code. Each tab is a `UITab`: a click shows its page and hides the others, and the file saves every page but GAME's hidden. Each row is a slider or a choice with a `UISetting` that names the player's choice it shows and sets, such as `MouseSensitivity`, kept like the volume; a choice of a quantity reads it from its option's words, so `67%` is a render scale of 0.67 and NONE no frame cap. Each row carries a `UIHint`, whose words the line beside the page shows while the pointer is on the row. A slider's `readout` is the text at its right that shows its value: a volume in percent, the mouse as a multiplier. CROSSHAIR is the game's own choice, which `project.json` lists under `choices`: its `UISetting` names it with `Game`, the engine keeps the player's pick, and `Hud` reads it with `choice("Crosshair")` to show the ticks, a dot, both or a ring. Each key of CONTROLS is a `UIKeyBinding`, which rebinds its action on the next press. The UI sends a `UIClickEvent` for any button, so one listener plays the click for all of them, flat. MUSIC and EFFECTS each name a bus that `project.json` lists in `soundBuses`. A sound that names none, such as every shot and splat, plays on its `defaultSoundBus`, Effects. The main menu holds a `Music` source, and the HUD one that `Hud` shows once a round is over. Both play under the music's volume (`bus`), and the engine silences a source while it is hidden.

More in [menus that pause the game](../../docs/ui/using.md#menus-that-pause-the-game), [text fields](../../docs/ui/using.md#text-fields), [settings](../../docs/ui/using.md#settings), [tabs](../../docs/ui/using.md#tabs), [key buttons](../../docs/ui/using.md#key-buttons), [hosting from the game](../../docs/net/using.md#hosting-from-the-game) and [interaction](../../docs/ui/using.md#interaction).

## The frame time

`bench.json` lists where `vkm bench` times the game: the spawn, the yard from above, the middle, a lane, a corner, a bunker, a round of the yard, the yard from a deck, the staging area, the woods, a player's view down through a dugout's roof, and a player's view from the south bunker across the middle, the marker at the hip. The highest and the lowest quality each have a budget there, for the average frame and for the slowest 1%.

More in [measuring a change](../../docs/tools/testing.md#measuring-a-change).

## Credits

Every model, texture and sound here is someone else's work, but for the field's own meshes (`assets/models/field`, `assets/models/fence`, `assets/models/ditch`), the marker, the players' masks, the targets and the pods, the splat, the damp ground's mask, the puddles' maps, the terrain and the prone and crawling clips, which are this project's. The trees' leaf cards are drawn from the trees' own textures.

| What | Asset | Author | Source | License |
|---|---|---|---|---|
| The players, their clips, and the arms in view | Universal Animation Library | Quaternius | [quaternius.com](https://quaternius.com/packs/universalanimationlibrary.html) | CC0 |
| The players' slide | Universal Animation Library 2 | Quaternius | [quaternius.com](https://quaternius.com/packs/universalanimationlibrary2.html) | CC0 |
| The jerseys and trousers | Fabric070 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Fabric070) | CC0 |
| The hoods | Fabric049 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Fabric049) | CC0 |
| The gloves and boots | Leather026 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Leather026) | CC0 |
| The marker's barrel, trim, steel and tank | Metal032 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Metal032) | CC0 |
| The marker's body | Metal046A | ambientCG | [ambientCG](https://ambientcg.com/view?id=Metal046A) | CC0 |
| The marker's wear | PaintedMetal004 | ambientCG | [ambientCG](https://ambientcg.com/view?id=PaintedMetal004) | CC0 |
| The marker's grips | Rubber004 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Rubber004) | CC0 |
| The marker's frame, its gauge and the loader's lid | Plastic006 | ambientCG | [ambientCG](https://ambientcg.com/view?id=Plastic006) | CC0 |
| Tires | Old Tyre | MP | [Poly Haven](https://polyhaven.com/a/old_tyre) | CC0 |
| The wreck | Covered Car | MP | [Poly Haven](https://polyhaven.com/a/covered_car) | CC0 |
| The netting's poles | Modular Electricity Poles | James Ray Cock | [Poly Haven](https://polyhaven.com/a/modular_electricity_poles) | CC0 |
| The lights | Security Light | Maximilian Schuster | [Poly Haven](https://polyhaven.com/a/security_light) | CC0 |
| Picnic tables | Wooden Picnic Table | Ulan Cabanilla | [Poly Haven](https://polyhaven.com/a/wooden_picnic_table) | CC0 |
| The scoreboard | Standing Chalkboard 01 | ParzivalCG | [Poly Haven](https://polyhaven.com/a/standing_chalkboard_01) | CC0 |
| Firs | Fir Sapling Medium | Rob Tuytel, Rico Cilliers | [Poly Haven](https://polyhaven.com/a/fir_sapling_medium) | CC0 |
| Trees and shrubs | Island Tree 02 | Rob Tuytel, Rico Cilliers | [Poly Haven](https://polyhaven.com/a/island_tree_02) | CC0 |
| Ammunition crates | Wooden Military Crate | Prabhjinder Singh | [Poly Haven](https://polyhaven.com/a/wooden_military_crate) | CC0 |
| Crates | Wooden Crate 01 | James Ray Cock | [Poly Haven](https://polyhaven.com/a/wooden_crate_01) | CC0 |
| Drums | Barrel 01 | Jorge Camacho | [Poly Haven](https://polyhaven.com/a/Barrel_01) | CC0 |
| Drums | Barrel 03 | Serhii Khromov | [Poly Haven](https://polyhaven.com/a/barrel_03) | CC0 |
| Concrete barriers | Concrete Road Barrier 02 | Amal Kumar | [Poly Haven](https://polyhaven.com/a/concrete_road_barrier_02) | CC0 |
| Brick | Factory Brick | Rob Tuytel | [Poly Haven](https://polyhaven.com/a/factory_brick) | CC0 |
| Coping | Concrete Floor Worn 001 | Dimitrios Savva, Rico Cilliers | [Poly Haven](https://polyhaven.com/a/concrete_floor_worn_001) | CC0 |
| The containers | Container Side | Dimitrios Savva | [Poly Haven](https://polyhaven.com/a/container_side) | CC0 |
| Barricades, spools, pallets, the decks' walls and the targets | Plywood | Rob Tuytel | [Poly Haven](https://polyhaven.com/a/plywood) | CC0 |
| Barricade frames, kickboards, spool drums, flag poles, the fence, the decks' timber, the ditches' and the dugouts' boards, the dugouts' joists and the targets' sills | Weathered Planks | Dario Barresi, Dimitrios Savva | [Poly Haven](https://polyhaven.com/a/weathered_planks) | CC0 |
| Dirt | Brown Mud Dry | Rob Tuytel | [Poly Haven](https://polyhaven.com/a/brown_mud_dry) | CC0 |
| Gravel | Gravel Ground 01 | Rob Tuytel | [Poly Haven](https://polyhaven.com/a/gravel_ground_01) | CC0 |
| The road | Asphalt 02 | Rob Tuytel | [Poly Haven](https://polyhaven.com/a/asphalt_02) | CC0 |
| The meadow | Rocky Terrain 02 | Amal Kumar | [Poly Haven](https://polyhaven.com/a/rocky_terrain_02) | CC0 |
| Netting | Net004A | ambientCG | [ambientCG](https://ambientcg.com/view?id=Net004A) | CC0 |
| A shot | Paintball Gun Shots | Arq1998 | [Freesound](https://freesound.org/people/Arq1998/sounds/408274/) | CC0 |
| The trigger on an empty hopper | Glock17_Trigger | Stoniac | [Freesound](https://freesound.org/people/Stoniac/sounds/842732/) | CC0 |
| A reload | paintball gun reload recorded sound Kevin Williams | 231189 | [Freesound](https://freesound.org/people/231189/sounds/708619/) | CC0 |
| A ball passing | Whoosh | qubodup | [Freesound](https://freesound.org/people/qubodup/sounds/60013/) | CC0 |
| A splat | splat11 | moshang | [Freesound](https://freesound.org/people/moshang/sounds/460876/) | CC0 |
| A splat | Mud Splat | Breviceps | [Freesound](https://freesound.org/people/Breviceps/sounds/445109/) | CC0 |
| A hit | clothing and punching | launemax | [Freesound](https://freesound.org/people/launemax/sounds/250031/) | CC0 |
| A hit counted | Latch Clicks | Nightflame | [Freesound](https://freesound.org/people/Nightflame/sounds/397602/) | CC0 |
| Steps on grass | Hiking Boot Footsteps on Grass | Fission9 | [Freesound](https://freesound.org/people/Fission9/sounds/521587/) | CC0 |
| Steps on gravel | Hiking Boot Footsteps on Gravel | Fission9 | [Freesound](https://freesound.org/people/Fission9/sounds/521588/) | CC0 |
| Steps on dirt | Footsteps_6_Dirt_shoe.wav | monte32 | [Freesound](https://freesound.org/people/monte32/sounds/353799/) | CC0 |
| Steps on asphalt | footsteps shoes walk road asphalt hard.flac | kyles | [Freesound](https://freesound.org/people/kyles/sounds/637556/) | CC0 |
| Steps on anything built | Footsteps on concrete | florianreichelt | [Freesound](https://freesound.org/people/florianreichelt/sounds/459964/) | CC0 |
| A landing | Landing_Gravel_2 | KieranKeegan | [Freesound](https://freesound.org/people/KieranKeegan/sounds/422750/) | CC0 |
| A slide | Dirt Sliding.wav | Laughingfish78 | [Freesound](https://freesound.org/people/Laughingfish78/sounds/537275/) | CC0 |
| A paint picked, and the buttons | Light Switch (on / off) | Breviceps | [Freesound](https://freesound.org/people/Breviceps/sounds/457037/) | CC0 |
| The countdown | Setting Electronic Timer Multiple Beeps | Rudmer_Rotteveel | [Freesound](https://freesound.org/people/Rudmer_Rotteveel/sounds/536421/) | CC0 |
| The whistles | metal whistle | strongbot | [Freesound](https://freesound.org/people/strongbot/sounds/568995/) | CC0 |
| The pod box taken | Satisfying Plastic Handle Unlock | LordForklift | [Freesound](https://freesound.org/people/LordForklift/sounds/448393/) | CC0 |
| A target rising | Spring Loaded Metal Door Creak Open Close 02 | leonelmail | [Freesound](https://freesound.org/people/leonelmail/sounds/429130/) | CC0 |
| A target rising and knocked down | Wood Hitting wood.wav | worthahep88 | [Freesound](https://freesound.org/people/worthahep88/sounds/319213/) | CC0 |
| A target knocked down | Wooden Thud (Mono) | Breviceps | [Freesound](https://freesound.org/people/Breviceps/sounds/449955/) | CC0 |
| The meadow | summer meadow with wind | Garuda1982 | [Freesound](https://freesound.org/people/Garuda1982/sounds/639459/) | CC0 |
| The meadow | Summer meadow - Houghton Lodge | richwise | [Freesound](https://freesound.org/people/richwise/sounds/815552/) | CC0 |
| The music | Get Ready | Komiku | [OpenGameArt](https://opengameart.org/content/get-ready) | CC0 |
