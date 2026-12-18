# Networking in a game

This page has the rules for a game that several people play together. It says how to start a server and join it, what a player is, what each computer may decide, and what is sent between them. Read it before you write gameplay for a networked game, as the rules shape every behavior in it.

The same programs run a game alone or together, and offline a behavior works as it does on the server. How the session works inside is [Inside networking](inside.md). Paintball is a whole game written this way (`examples/paintball/README.md`).

> The one idea: **one question decides who moves what.** `simulates(scene, entity)` is true for everything on a server and offline. On a client it is true for the character it plays, for what that character is pushing, and for anything at or below a `NetLocal` or a camera.

## Running one

```
vkm_server  [project] [--port N]             # host the game, no window
vkm_runtime [project] --connect host[:port]  # join a game
vkm_runtime [project]                        # single player
```

`project.json` says how many seats the game has, one for each player, its port, and the longest lag that the session makes up for:

```json
{ "maxPlayers": 4, "netPort": 27750, "maxLag": 1.0 }
```

A connection past the last seat is refused with a reason, and a project with zero seats cannot be hosted. A port on the command line wins over `netPort`. `maxLag` is a round trip in seconds ([lag compensation](#lag-compensation)).

**A server holds every seat's commands of the longest frame**: `maxPlayers` times `NET_COMMAND_RATE` datagrams a second, for `Config::MAX_FRAME_ACCUMULATOR` seconds, and it reads no more than that in one frame. It asks the system for room for them. Linux gives a socket at most `net.core.rmem_max` bytes, so a server for many players needs it raised. Without that, what comes on top in one long frame is lost as if on the way, and the server's log says once, at Info, how much it asked for, what it got and `net.core.rmem_max`.

**`vkm_server` is the only host, and it does not play.** It owns no entity, and every player is a client. To host and play on one computer, `vkm run --players N` starts a server and N players. The server opens no window, but it runs the same systems as the runtime, so it moves the world exactly as its clients do. **The editor never hosts or joins.**

## What a player is

The game says what a joining player gets, in a function of its module that the engine calls by name:

```cpp
VKM_MODULE_ENTRY
void vkmSetupNetwork(GamePlayers& players) {
    players.onSpawn(
        [](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
            return /* the entity this player drives, or a null id to refuse */;
        },
        [](Scene& scene, ResourceManager&, PlayerId id, EntityId entity) {
            /* the player left */
        });
}
```

`GamePlayers` (`system/script/game_handles.h`) holds only what this needs: `onSpawn`, and `spawn`, which builds the player's prefab on every end. It lasts as long as the callbacks, so they may keep a reference to it. Without the function a project is for one player, and `vkm_server` refuses to serve it. Returning a null id refuses the join (`NetRefusal::Declined`). That is how a game says "the match has started".

**Offline, the same callback seats the player at this computer**, as `OFFLINE_PLAYER`. It is called once for each world, before anything in the world starts. A world for which it returns a null id, such as a menu, seats no one. When a session opens in that world, the player leaves through the second callback, and is seated again once the game plays offline. So one game's code serves both: offline is a server with its one player at the keyboard.

## The five questions

A behavior asks them by a plain call, so a behavior for many players reads like one for a single player:

| Ask | When | Offline |
|-----|------|---------|
| `isSimulated()` | before writing a transform, a velocity, anything the world can see | always true |
| `isMine()` | before touching the camera, the pointer, the HUD - anything about *this* player | true for the seated player's entity; for everything where none is seated |
| `command()` | instead of reading the device inside a fixed update | the local command, where `isMine()` is true |
| `isReplaying()` | before anything that should happen once, such as an effect, as a corrected client runs a tick again; `spawn` and `instantiate` do not ask for you | always false |
| `isAuthority()` | before deciding what is shared - a score, a door - or `instantiateShared` | always true |

A server simulates every player and owns none. Offline every character is simulated, but only the seated one takes the keys. So in a scene with four characters one plays and the other three stand still, as a server leaves those that nobody took.

## Messages

A message is something a player says that must arrive, such as a move, a name or a choice in a lobby:

```cpp
const uint8_t move[] = {MOVE, from, to};
net().sendMessage(move, sizeof move);

// on the server, and offline
subscribe([this](const PlayerMessageEvent& said) { apply(said.player, said.bytes); });
```

On the server each message arrives once, in the order its player sent it, as a `PlayerMessageEvent` (`net/net_events.h`). Offline a message comes back to the game at the next event flush, from the seated player and entity, so one handler serves both. **Messages go from a client to the server only.** The server answers in replicated components. Something the player holds from tick to tick is the command's payload, not a message ([input](../input.md#on-the-tick)).

## What replicates

The engine sends `Transform`, `Rigidbody`, `CharacterController` (`grounded`, `jumping` and `crouched` only), `Ragdoll` (`active` only) and `NetSpawn` (`registerEngineNetTypes`). A project adds its own types in `vkmSetupNetwork`, and only there:

```cpp
NetSchema::replicate<Health>();
```

The type's reflect block names it and lists the fields that travel. A list (a `std::vector`, but not of `bool`) travels element by element, up to its first `MAX_LIST_ELEMENTS`. To send less than every field, give the type a codec of its own (`NetSchema::replicate` says how). Two builds whose fields differ refuse each other. A type with a codec is compared by its name alone, so two builds whose codecs differ are not told apart.

**Only movement is predicted.** On the entity that a player drives, the player's computer predicts `Transform`, `Rigidbody` and `CharacterController`. Any other replicated component there is overwritten at each snapshot with what the server held a round trip ago, so a cooldown or a count would step back. Do not replicate such state, or let only the server change it.

**An effect that the server counts.** To play an effect at every end, let the server raise a replicated count, and play the effect when a `CountWatch` (`net/replication/count_watch.h`) sees it rise. Do not play it whenever the value changes: a client's behaviors start before its first snapshot, so they would take the count so far as news. The count can rise by several between two looks, when a frame is slow or packets are lost, and `rise()` says by how many. If each one needs data of its own, keep a list of the latest few beside the count.

## What does not replicate

**Replicate causes, not effects.** What every end can work out from what is already sent must not be sent too, or two things would write it. So the engine does not send:

- **The bones of a ragdoll that is off.** Each end poses them from the clip it plays. `Animator` does not replicate, so let the game pick the clip from replicated state.
- **A static body**, and **a fixed mesh without a body**. Both ends read them from the same scene file.
- **Anything at or below a `NetLocal`**: what every end works out for itself, such as scenery that moves by the clock. Move it by a behavior's `worldTime()` and every end moves it alike.
- **A camera, and anything below it.** Each end turns its own for its own player, as a `FollowCamera` does, so a scene's camera needs no `NetLocal`.
- **An entity inside a prefab instance.** Both ends build it from the same file. So put a ragdoll on a character that stands in the scene itself.

If you put one of the game's replicated components on such an entity, an error says so once, on every end and in the editor. The server would change the component, and no client would ever hear of it.

## Spawning

A behavior's `instantiateShared(prefab, at)` (`NetSession::spawn`) builds a prefab on the server and on every client, also on those that join later. Offline it builds it here. **There is no despawn call**: destroy the root, and the clients drop it too. The prefab must lie inside the project, because a client opens the path that the server names.

## Changing scene

A server that loads another scene (`BehaviorBase::loadScene`) takes its players along. It calls the spawn callback again for every seated player, who keeps the same number, and each client loads the scene it is told. The path must name a JSON file inside the project. A player whom the callback gives nothing in the new world is let go. Someone who joins later is told which scene to load.

A client that cannot load the scene loses the session, as after a lost connection ([limits](#limits)). A client that loads a world of its own, as a menu's Quit does, leaves the session and plays offline.

## Lag compensation

A player aims at what the screen shows, which is a moment already past. On the server, `NetSession::Rewind` puts every other player back where the shooter saw them, for one query:

```cpp
{
    const NetSession::Rewind rewound = net().rewind(scene(), entity());
    if (const auto hit = raycast(scene(), origin, Math::computeForward(command().view), range, filter)) { ... }
}
```

Ask inside the braces and act outside them: at the closing brace everyone is put back. Offline and on a client it does nothing. Only the players' own entities are moved, not their bones or anything else.

**`maxLag` in `project.json` is how long a round trip the session makes up for.** Up to it a shot is judged where the shooter saw the target, and a player's own character is corrected. A player with a longer one plays on: the shots are judged at the oldest poses kept, the character is no longer corrected, and the log says so once. A longer `maxLag` lets a slow player hit others longer after they took cover.

## The handshake

A client can join only a server that runs the same game: the same replicated components, the same actions in `project.json` (in any order), the same entry scene and the same `tickRate`. Any difference is refused (`NetRefusal::Mismatch`, `NetRefusal::TickRate`). The client logs why, and the server logs the first such refusal. A server of another engine build is refused as `NetEnd::OtherBuild`. Packets are neither encrypted nor signed.

## Limits

- **After a lost connection the world stands still.** The session is `NetRole::Disconnected` until the game loads a world of its own, which it plays offline. `isDisconnected()` and `ending()` say what happened, and `refusal()` says why a join was refused. What to show the player is up to the game.
- **At most 64 players in a game** (`Config::MAX_PLAYERS_PER_GAME`), **and from 4 to 480 ticks a second** (`Config::MIN_TICK_RATE`, `Config::MAX_TICK_RATE`). A session works alike at every tick rate in that range.
- **A player's commands wait at the server at most `NET_QUEUE_SECONDS` longer than the next tick and a lost packet need.** It is a design number of the wire, and trades input delay against replays: every player's input is delayed by up to that much, and a shorter wait skips more commands on a link that loses or bunches packets, each skip a correction that the client replays. A skipped command keeps its presses.
- **A message is at most `Network::MAX_MESSAGE_BYTES` bytes**; `sendMessage` refuses a longer one and answers false.
- **A component is at most `MAX_COMPONENT_BYTES` bytes as it travels.** A larger one is not sent, and the server's log names it once.
- **A position is sent to the millimeter, within the physics' world**: `Quantize::WORLD_EXTENT` (vkmPhysics' `MAX_EXTENT`) from the origin along each axis. A speed and a spin are sent within the physics' `MAX_SPEED`. A value past its limit is sent as the edge, and a warning says so once.
- **An entity in a slot past `SlotAllocator::MAX_CLAIMED_INDEX`** (about four million) is not sent, as a client makes none there. An error says so once.
