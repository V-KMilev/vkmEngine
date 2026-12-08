# Paintball

A walled yard of crates, barrels and walls, first person, for two to four players online. Each hit splats your paint where it lands, on the yard or on the player struck. The first to 10 hits wins the round, and the yard starts again. Offline it is a practice yard for one.

```sh
vkm new yard -t paintball   # your own copy of the example
cd yard
vkm run --players 2         # a server and two players, on this machine
vkm run                     # or alone, offline
vkm edit                    # or open it in the editor
```

In the engine's source tree, `./tools/vkm run examples/paintball --players 2` plays it where it is. Across machines, [running one](../../docs/net/using.md#running-one) has the commands.

W A S D move, Space jumps, the mouse looks, the left button fires, 1 to 4 pick red, blue, green or yellow, and Escape opens the menu.

The game is written once for every end: the same behaviors run on the server and on each player's machine, and ask which end they are on before they act. This page walks through all of `src/`, in the order you would write it. [Networking](../../docs/net/using.md) is the reference.

## The project

`project.json` lists the actions, the scene the game opens on, and how many play. A server takes no more than `maxPlayers`, and a player joins only a server whose actions and entry scene are the same as theirs:

<!-- snippet: project.json -->
```json
"entryScene": "scenes/yard.json",
"icon": "icon.png",
"maxPlayers": 4,
"name": "Paintball",
```

`src/module.cpp` holds the module's entry, `VKM_GAME_MODULE()`, and one more: `vkmSetupNetwork`, which says what a player is and what of theirs the wire carries. A project without it plays alone, and `vkm_server` refuses to serve it.

More in [the handshake](../../docs/net/using.md#the-handshake) and [the gameplay module](../../docs/script/using.md#the-gameplay-module).

## The yard

`scenes/yard.json` holds the walls, crates and barrels, four spawn points (the children of `Spawn Points`), the camera, the round's `Match`, the HUD and the pause menu. The scenery is static, so every end reads it from the same file and none of it is sent. The scene holds no player: each is spawned as they join, and offline the one player is spawned the same way.

The camera is a `FollowCamera` at no distance, so it looks out from its target. It has none in the file: each end points it at its own player's eye.

<!-- snippet: scenes/yard.json -->
```json
"FollowCamera": {
  "distance": 0.0,
  "height": 0.0,
  "lookAction": "",
  "maxPitch": 1.48353,
  "minPitch": -1.48353,
  "sensitivity": 0.0025,
  "target": 0
},
```

A player is `prefabs/player.json`: a `CharacterController` carrying the `Runner` and `Marker` behaviors, an `Eye` that the camera looks from and shots start at, and a body with its rig and an `Outline`.

More in [what does not replicate](../../docs/net/using.md#what-does-not-replicate), [cameras](../../docs/render/using.md#cameras) and [prefabs](../../docs/io/using.md#prefabs).

## Who a player is

`vkmSetupNetwork` names the game's two replicated components and the spawn:

<!-- snippet: src/module.cpp -->
```cpp
NetSchema::replicate<Paintball::Score>();
NetSchema::replicate<Paintball::Paint>();
```

On a join the spawn takes the spawn point farthest from every player already in the yard, of the children of `Spawn Points` (`findNamed`, as a behavior finds a name), builds the player prefab there for every end (`players.spawn`), and gives it its paint and a new score. A null id refuses the join, as a yard with no spawn point would:

<!-- snippet: src/module.cpp -->
```cpp
[&players](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
    const std::optional<Transform> at = freeSpawnPoint(scene);
    const EntityId player = at ? players.spawn(scene, resources, PLAYER, *at) : EntityId{};
    if (!player) return player;
    const Paintball::PaintColor paint = Paintball::paintFor(scene, id);
    Paintball::keptPaints()[id] = paint;
    scene.add(player, Paintball::Paint{paint});
    scene.add(player, Paintball::Score{});
    return player;
},
```

Offline the same spawn seats the one player at this end, so the practice yard is this code too. `paintFor` (`src/paint.h`) gives a player the paint they had last round unless another wears it, else the first nobody wears; there are as many paints as seats. Each player's paint is kept in `keptPaints()`, a static on the server, as a round's restart spawns every player anew. When a player leaves, the second callback forgets their paint and destroys their entity.

More in [what a player is](../../docs/net/using.md#what-a-player-is) and [spawning](../../docs/net/using.md#spawning).

## The state on the wire

Beyond a player's pose, the server tells every end two components of theirs, plain structs reflected like any other:

<!-- snippet: src/paint.h -->
```cpp
/// The paint a player shoots. The server writes it, as its player asks.
struct Paint {
    PaintColor color = PaintColor::Red;
};

/// Where one shot landed, as the server judged it.
struct Shot {
    glm::vec3        landed   = {0.0f, 0.0f, 0.0f};
    glm::vec3        normal   = {0.0f, 0.0f, 0.0f};
    Engine::EntityId struck;
    bool             onPlayer = false;
};

/// What a player's marker did this round, as the server counts it.
struct Score {
    static constexpr size_t KEPT = 4;  ///< The latest shots `latest` holds. An end that looks after more than these shows only these.

    uint32_t          hits  = 0;
    uint32_t          shots = 0;
    std::vector<Shot> latest;
};
```

Only the server writes them. A score holds the causes, and every end works out the rest from it: the leader, the winner, and where to draw each shot's splat. Nothing that can be worked out is sent. It keeps the latest shots, not only the last, as an end can hear of several at once; a list travels element by element, so the wire carries only the shots it holds.

More in [what replicates](../../docs/net/using.md#what-replicates).

## Running

`Runner` (`src/runner.h`) moves a player. It runs at every end and moves the body only where `isSimulated()` says this end does: on the server for every player, and on a player's own machine for theirs, predicted at once. In `onFixedUpdate` it reads the tick's command, whose `view` is where the player looked as they pressed, and faces the body that way, level:

<!-- snippet: src/runner.cpp -->
```cpp
CharacterController* walk = tryGet<CharacterController>();
if (!walk || !isSimulated()) return;
walk->moveInput = alongView(axis("Move/Right"), axis("Move/Forward")) * runSpeed;
if (pressed("Jump")) walk->jumpRequested = true;
get<Transform>().rotation = level(command().view);
```

On the server `axis` and `pressed` read the command the player sent, so the server moves each player as they asked. The clips play at every end by the speed the body moves at, which for the others is the server's, so they run as they are seen to.

Only a player's own end gives them the camera. Once `isMine()`, the camera follows the `Eye`, the body's meshes are kept out of the eye but still cast their shadow, and the cursor is captured for mouse-look:

<!-- snippet: src/runner.cpp -->
```cpp
FollowCamera* follow = scene().tryGet<FollowCamera>(camera());
if (!follow) return;
follow->target = findPart(EYE);
scene().get<Transform>(camera()).rotation = level(worldRotation());
for (const EntityId part : HierarchyOperations::collectSubtree(scene(), entity())) {
    if (Mesh* mesh = scene().tryGet<Mesh>(part)) mesh->seenBy = SeenBy::AllButEye;
}
input().setCursorMode(Vkm::Platform::CursorMode::Disabled);
```

More in [the five questions](../../docs/net/using.md#the-five-questions), [input on the tick](../../docs/input.md#on-the-tick) and [what a mesh promises](../../docs/render/using.md#what-a-mesh-promises).

## Choosing a paint

A paint is chosen once, so it is a message rather than input held from tick to tick. The player's own end sends the paint's name as its key is pressed; each paint's action is `Paint/` and the paint's name. `PAINTS` (`src/paint.h`) lists the paints, so the code walks that list, never the enum's numbers, and the message names the paint, so it means the same one however the enum is ordered:

<!-- snippet: src/runner.cpp -->
```cpp
for (const PaintColor paint : PAINTS) {
    const std::string name = Reflect::enumName(paint);
    if (!pressed("Paint/" + name)) continue;
    const std::vector<uint8_t> said(name.begin(), name.end());
    net().sendMessage(said.data(), said.size());
}
```

The server hears it as a `PlayerMessageEvent`, reads the name back with `Reflect::enumFromNameChecked`, which refuses a name that is no paint, and takes the paint unless another player wears it. Offline the message comes back to this end, so one handler serves both. Messages only go up, so the answer comes back in the replicated `Paint`:

<!-- snippet: src/runner.cpp -->
```cpp
subscribe([this](const PlayerMessageEvent& said) {
    if (said.entity != entity()) return;
    PaintColor wanted = PaintColor::Red;
    const std::string name(said.bytes.begin(), said.bytes.end());
    if (!Reflect::enumFromNameChecked(name, wanted) || isWorn(scene(), wanted)) return;
    get<Paint>().color        = wanted;
    keptPaints()[said.player] = wanted;
});
```

More in [messages](../../docs/net/using.md#messages).

## Shooting

A shot is the server's to judge. `Marker` (`src/marker.h`) fires on the tick's `Fire`: the shooter hears it at once, and the server, the authority, judges it:

<!-- snippet: src/marker.cpp -->
```cpp
if (!pressed("Fire")) return;
// Its player hears it at once, the others when the server's count reaches them.
if (isMine() && !isReplaying()) playSound(shot, 1.0f, SPREAD);
Match* match = findInScene<Match>();
if (isAuthority() && match && !match->winner()) fire();
```

A player's machine replays its recent ticks as the server's word on them arrives, so `isReplaying()` keeps the sound to the live tick, or it would play again.

The shooter aimed at what their screen showed, a moment behind the server. So for the one cast the server puts every other player back where the shooter saw them, and puts them back again when `rewound` goes:

<!-- snippet: src/marker.cpp -->
```cpp
const NetSession::Rewind rewound   = net().rewind(scene(), entity());
const std::optional<RayHit> struck = cast(eye, aim, range);
if (!struck) return;
```

Each shot goes first in the score's list, and the oldest past `KEPT` drops off its end:

<!-- snippet: src/marker.cpp -->
```cpp
++score->shots;
score->latest.insert(score->latest.begin(), Shot{});
if (score->latest.size() > Score::KEPT) score->latest.pop_back();
```

A hit on a player counts in `hits`, and where it landed is kept in the struck player's own frame, so every end lays the paint where it struck them, wherever they have run since:

<!-- snippet: src/marker.cpp -->
```cpp
if (scene().has<Score>(struck->entity)) {
    ++score->hits;
    judged.struck   = struck->entity;
    judged.onPlayer = true;
    toFrame         = glm::inverse(HierarchyOperations::computeWorldMatrix(scene(), struck->entity));
}
judged.landed = toFrame * glm::vec4(struck->point, 1.0f);
judged.normal = glm::mat3(toFrame) * struck->normal;
```

More in [lag compensation](../../docs/net/using.md#lag-compensation) and [queries](../../docs/physics/using.md#queries).

## Showing a shot

Every end that draws shows each shot as the server's count of shots rises. A `CountWatch` says by how many, and never for the first count it sees, so a player who joins mid-round is not shown every shot before them. Several since the last look show oldest first, as far back as the score keeps them:

<!-- snippet: src/marker.cpp -->
```cpp
const size_t fired = std::min<size_t>(m_shots.rise(score->shots), score->latest.size());
for (size_t back = fired; back > 0; --back) {
    showShot(score->latest[back - 1], score->shots - static_cast<uint32_t>(back - 1), paint->color);
}
```

Each shot says for itself whether it struck a player (`onPlayer`): a hit and a miss in one look are each shown where they landed. A player struck whom this end does not hold has nowhere to wear the paint, and `struck` names none.

The splat is `prefabs/splat.json`: a white paint `Decal`, a burst of particles and a sound. It is an effect, so each end builds its own (`instantiate`, not shared), tints it the shooter's paint, and on a player parents it to them, so it rides with them:

<!-- snippet: src/marker.cpp -->
```cpp
const EntityId splatted = instantiate(splat, at, fired.onPlayer ? fired.struck : EntityId{});

const glm::vec4 paint = colorOf(color);
const EntityId  stain = HierarchyOperations::findInSelfOrDescendants<Decal>(scene(), splatted);
if (Decal* decal = scene().tryGet<Decal>(stain)) decal->color = glm::vec3(paint);
```

The server draws nothing, so `showShot` returns there first. Each player's `Outline` is set to their paint every frame, from the replicated `Paint`.

More in [what replicates](../../docs/net/using.md#what-replicates), [decals](../../docs/render/using.md#decals), [particles](../../docs/particle.md), [outlines](../../docs/render/using.md#outlines) and [behavior](../../docs/script/using.md#behavior).

## The round

`Match` (`src/match.h`) rides an entity of its own in the yard. Every end reads the leader and the winner off the replicated scores, so neither is sent:

<!-- snippet: src/match.cpp -->
```cpp
EntityId Match::winner() {
    const EntityId best = leader();
    return best && scene().get<Score>(best).hits >= static_cast<uint32_t>(hitsToWin) ? best : EntityId{};
}
```

Only the restart is the server's. `roundPause` seconds after a win it restarts the scene, which takes the players along: each is spawned again through the same spawn, with a new score and the paint they kept:

<!-- snippet: src/match.cpp -->
```cpp
if (!isAuthority() || m_ending || !winner()) return;
m_ending = true;
// A reload spawns each player again, with a new score.
after(roundPause, [this] { restartScene(); });
```

More in [changing scene](../../docs/net/using.md#changing-scene).

## The HUD

The HUD is a canvas in the yard: the crosshair and your score in your paint, the leader in theirs, the goal, and the winner. `Hud` (`src/hud.h`) finds this end's player by `net().localEntity()` and reads their replicated `Score` and `Paint` every frame, so every end shows the same round. A server seats no player, so it shows nothing:

<!-- snippet: src/hud.cpp -->
```cpp
const EntityId me = net().localEntity();
Marker* marker = findBehavior<Marker>(me);
Match* match = findInScene<Match>();
const Score* score = scene().tryGet<Score>(me);
const Paint* paint = scene().tryGet<Paint>(me);
if (!marker || !match || !score || !paint) return;
```

The pause menu is a canvas whose `toggleAction` is `Menu`, so the engine shows and hides it on Escape; Resume and Quit are the HUD's to answer. In a session it does not hold the world, which is the server's, so the yard plays on behind it:

<!-- snippet: src/hud.cpp -->
```cpp
const EntityId menu = findNamed("Pause Menu");
onClick(findNamed("Resume"), [this, menu] { setHidden(scene(), menu, true); });
onClick(findNamed("Quit"), [this] { quit(); });
```

More in [the component model](../../docs/ui/using.md#the-component-model), [menus that pause the game](../../docs/ui/using.md#menus-that-pause-the-game) and [interaction](../../docs/ui/using.md#interaction).
