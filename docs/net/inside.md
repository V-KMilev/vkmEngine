# Inside networking

This page follows a network session from the moment it opens. It says what each end does in a frame, how entities are named, and what a snapshot and a command carry. It also says how a client predicts, is corrected and hides the delay. Read it before you change anything that is sent, or anything that runs when a client corrects itself.

What a game writes is in [Networking in a game](using.md). The connection itself is vkmNetwork's: joining, numbering and acknowledging packets, messages, saying goodbye and time-outs (`modules/vkmNetwork/docs/how-it-works.md`).

## The pieces

`NetSession` is owned by `Engine` and reached through `FrameContext`. It is not a `System`, because it has work both before and after the systems of a frame, and only the Engine may call that work.

The session holds one half at most. `host` makes a `NetServer`, over a `Network::Host`: it has the seats, checks who may join, queues commands and writes snapshots. `connect` makes a `NetClient`, over a `Network::Guest`: it predicts, is corrected and draws the others late. `close` destroys the half. The role says which half there is. With none it is offline, or `NetRole::Disconnected` for a client whose server ended the session. Two things outlive a half: the game and the world as loaded (`NetGame`), and the names of the server's slots (`NetNames`).

Each frame, `Engine::run` (`app/engine.cpp`) calls the session in this order:

1. The session's timers advance by the wall clock, so a paused game still notices that the other end has left.
2. What arrived is applied, and whoever joined is seated.
3. Players' messages go to the event bus, the pacing is set, and what the client does not own is placed where it is drawn.
4. If a snapshot corrected the client, the ticks since are run again.
5. Each new tick takes its command, and keeps what it leaves.
6. The frame's systems run inside `NetSession::Drawn`, which holds a correction's offset in the scene for them alone.
7. The prefabs that the server spawned are built, from the frame's budget for work that no frame waits for ([Work ahead of need](../core/work-ahead-of-need.md)).
8. `send` sends snapshots or commands.

## Offline

Offline the game's own callback [seats this end's player](using.md#what-a-player-is). `Engine::run` asks for it after `receive` (`seatOfflinePlayer`), in any frame in which the program plays the world (`Clock::isPlayed`). So the player is there before anything in the world starts, even when a menu stops time from the first frame. A world that the editor only shows never gets one.

When another world replaces this one, the player's entity goes with the old world and `DespawnPlayer` is not called, as when a server changes scene.

`isMine`, `commandFor`, `localEntity`, `localPlayer`, `playerCount` and an offline message answer for this player as a client's do for its own.

## Identity is the server's slot

On the wire an entity is named by its slot in the server's `Scene`. Both ends load the same scene file, which records the slots. The program tells the session which world it opened (`NetSession::setWorld`), with a fingerprint of it (`fingerprintWorld`). A client keeps a table of what the server's slots name in its own scene (`NetNames`). While it plays, the entities it makes for itself take slots above those that the server is likely to use (`Scene::reserveSlotsBelow`). The slots matter because the simulation walks entities in slot order, and a replay must visit bodies in the server's order.

## Snapshots

A snapshot carries a component only when its quantized bytes differ from what that connection has **confirmed that it received** (`NetBaseline`). It does not compare with what was sent, or a client that missed a packet would never be told again. So someone who joins is told the whole world, and a world where nothing moves sends almost nothing. A snapshot is one packet: the connection's own entity is chosen first, in every one, and what does not fit waits for the next. How precisely each field is sent is in `net/wire/quantize.h`, and what each may hold is the physics' own range (`MAX_EXTENT`, `MAX_SPEED`). **Zero is exact for every signed field** (`Network::toSigned`), as an inexact zero would make every resting body drift.

One rule says which entities are never sent: `netSilence`. A server applies it once for each round of snapshots (`NetSilenceMap`). When one of the game's replicated components lands on such an entity, `NetSilenceWatch` reports it once, on every end, in the frame it is added. The engine's own types are not reported, as a static floor is left out on purpose (`isEngineNetType`).

## How much is kept

A session runs from 4 to 480 ticks a second, so nothing that stands for a time is written as a count of ticks. `net/latency/timing.h` works each count out from the tick rate and the project's `maxLag`:

| What | How much |
|------|----------|
| commands that wait at the server | from `queueLeast`, the next tick's and those of one lost packet, to `queueMost`, `NET_QUEUE_SECONDS` more |
| what a client draws behind the server's clock | `NET_SNAPSHOTS_BEHIND` snapshots, the one to come and one that is lost, or more when they come unevenly |
| commands, players' poses and unconfirmed snapshots | `historyTicks`: `maxLag`, and what the two rows above add to it |

## Commands

Each command packet carries every command that the server has not yet heard, the newest first, as far as it has room. A press lives in one command only, and asking for a lost packet again would bring it after its tick. **A client runs its own tick on the command as the wire rounds it** (`asSent`), so both ends run the same one, and on a link that loses nothing a client never has to run a tick again.

The server runs one command in each tick, in order, and none twice (`NetCommandBuffer`). When none has come, it repeats the last one without its presses, and after `queueMost` repeats without its movement too. The command that comes too late still gives its presses. When more than `queueMost` have waited through every tick between two snapshots, it skips the oldest and keeps their presses. A burst that the next ticks run off skips none.

## Pacing

Two clocks that should run at one rate drift apart, and the drift shows as a queue of commands at the server that slowly fills or runs dry. Every snapshot says how low the queue was. The client then runs its ticks a little faster or slower, so that at least `queueLeast` always wait, and more when the readings spread (`NetPacing`). **Only how often ticks run changes, never their length.** The step is `Clock::fixedStep()` on every end, so a replay runs exactly what the server ran.

## Prediction and correction

A client runs its own character at once, and keeps where it was at each tick. A snapshot says where the server had it at one of those ticks. A difference that the wire's rounding can make is ignored (`NetClient::rounding`). Above it the server is right, and **every tick since is run again** ([Replay](#replay)).

The picture does not jump. The difference becomes an offset that fades within a fraction of a second, and is in the scene only inside `NetSession::Drawn`. Each predicted body has its own, so a leased crate and the character pushing it ease together. A body that is further off than its own size and what it moves during the lag is drawn in its new place at once, as it was put there (`NetClient::easedMost`).

Only the `Transform`, `Rigidbody` and `CharacterController` of what this end predicts survive the reading of a snapshot (`NetClient::savePredicted`). `Collider` does not replicate, so a character that began or ended a crouch within the last round trip can be predicted wrong.

## Replay

A tick that is run again must depend on nothing but the world and the command. `System::isReplayed()` says which systems run in a replay: `BehaviorSystem`, `PhysicsSystem`, `CharacterControllerSystem` and `WaterSystem`. Animation does not, because a clip moved on twice would be a tick ahead, and a marker passed twice would play a footstep twice. `RagdollSystem` does not, as both ends pose the bones for themselves.

A replay leaves out three things: **`EventBus::flush()`**, which would deliver this frame's events twice, **`InputMap::beginTick()`**, as the session hands over the original command, and **contact events**. A body that this end does not decide about cannot be moved during it. State that does not replicate, such as a behavior's members or animation, is not set back.

## Leasing

A client also simulates the bodies that its character touches, and what those touch. Without that, a crate it pushes would be predicted as a wall. These bodies are leased: `PhysicsSystem` reports them in each tick (`NetSession::lease`), by following the tick's contacts and joints from the character. It does not go on through a body that cannot move, or the floor would lease the whole world. It does not go on to another character. It leases only bodies of the server's, as the client already runs its own. A lease ends a moment after its last report (`LEASE_SECONDS`), and a leased body is corrected together with the character.

## Interpolation

What the client does not own is drawn between two poses that the server sent (`NetInterpolation`). Both ends' clocks run on real time, so the client knows the server's by the newest tick it heard and the time since, and draws the world at a delay behind it. A late snapshot moves that clock by a snapshot's interval, and the drawn clock closes such an error at most a tenth faster or slower than real time (`NetInterpolation::MAX_DILATION`), which is not seen. After a silence it closes the same share of what it owes in the same number of snapshots, and it never runs back. It never goes past the newest pose, so when no packets come the others stand still.

## The connection

A packet is never sent again. A message goes along in every packet until the other end has acknowledged it. Snapshots and commands are sent at fixed rates by the wall clock (`snapshotRate`, `NET_COMMAND_RATE`). There is at most one snapshot for each tick, and one packet a frame, so a slow frame never ends in a burst.

A join begins with a Hello. It carries fingerprints of the replicated types, of the actions (`InputMap::actionFingerprint`) and of the scene that was loaded, and the tick rate (`HelloBody`). Before those, vkmNetwork checks that both ends speak the same protocol (`NET_PROTOCOL`). The server answers with a Welcome, and sends no snapshot until the client's first packet after it.

**Seats.** Everything about a player is made when they join and destroyed when they leave: the connection, the baseline and the command queue. State left over would describe changes to a world that the next player never held.
