# Inside networking

This page follows a network session from the moment it opens. It says what each end does in a frame, how entities are named, and what a snapshot and a command carry. It also says how a client predicts, is corrected and hides the delay. Read it before you change anything that is sent, or anything that runs when a client corrects itself.

What a game writes is in [Networking in a game](using.md). The connection itself is vkmNetwork's: joining, numbering and acknowledging packets, messages, saying goodbye and time-outs (`modules/vkmNetwork/docs/how-it-works.md`).

## The pieces

`NetSession` is owned by `Engine` and reached through `FrameContext`. It is not a `System`, because it has work both before and after the systems of a frame, and only the Engine may call that work.

The session holds one half at most. `serve` makes a `NetServer`, over a `Network::Host`: it has the seats, checks who may join, queues commands and writes snapshots. `connect` makes a `NetClient`, over a `Network::Guest`: it predicts, is corrected and draws the others late. Given an address in words, the client first finds the server on a thread of its own (`NetClient::lookUp`), and opens its guest in the first `receive` after the answer. So neither a frame nor the program's end waits for the system's lookup. `host` first starts the game's server as a child process, and connects to it. `close` destroys the half, and stops that server on a thread, as it takes a moment to end. The role says which half there is. With none it is offline, or `NetRole::Disconnected` for a client that lost its session and has not closed it. Two things outlive a half: the game and the world as loaded (`NetGame`), and the names of the server's slots (`NetNames`).

Each frame, `Engine::frame` (`app/engine.cpp`) calls the session in this order:

1. The session's timers advance by the wall clock, so a paused game still notices that the other end has left.
2. What arrived is taken, and whoever joined is seated. A client applies what a snapshot says of the entities that it predicts, and queues the rest. It builds the prefab of the entity it drives as soon as a snapshot spawns it, since the ticks that follow run it.
3. Players' messages go to the event bus, the pacing is set, and what the client does not predict is brought to the tick it draws ([Interpolation](#interpolation)).
4. If a snapshot corrected the client, the ticks since are run again.
5. Each new tick takes its command, and keeps what it leaves.
6. The frame's systems run inside `NetSession::Drawn`, which holds a correction's offset in the scene for them alone.
7. The other prefabs that the server spawned are built, from the frame's budget for work that no frame waits for ([Work ahead of need](../core/work-ahead-of-need.md)).
8. `send` sends snapshots or commands.

## Offline

Offline the game's own callback [seats this end's player](using.md#what-a-player-is). `Engine::frame` asks for it after `receive` (`seatOfflinePlayer`), in any frame in which the program plays the world (`Clock::isPlayed`). So the player is there before anything in the world starts, even when a menu stops time from the first frame. A world that the editor only shows never gets one.

When another world replaces this one, the player's entity goes with the old world and `DespawnPlayer` is not called, as when a server changes scene.

`isMine`, `commandFor`, `localEntity`, `localPlayer`, `playerCount` and an offline message answer for this player as a client's do for its own.

## Identity is the server's slot

On the wire an entity is named by its slot in the server's `Scene`. Both ends load the same scene file, which records the slots. The program tells the session which world it opened (`NetSession::setWorld`), with a fingerprint of it (`fingerprintWorld`). A client keeps a table of what the server's slots name in its own scene (`NetNames`). While it plays, the entities it makes for itself take slots above those that the server is likely to use (`Scene::reserveSlotsBelow`). One that it made before it joined, such as a HUD, can stand in a slot that the server names. The server's entity is then made at another slot, and the client's log says so once. The slots matter because the simulation walks entities in slot order, and a replay must visit bodies in the server's order.

## Snapshots

A snapshot carries a component until that connection has **confirmed one that said it as it is now**, in its quantized bytes, with nothing else said of it since (`NetBaseline`). Going by what was sent would leave a client that missed a packet without it. Going by the last confirmed value alone would leave it with a value that changed and went back within a round trip, as a snapshot can have come and its acknowledgement not. A component taken off and an entity's end go by the same rule. A component that names an entity is read as it comes, so it is said again once the client has that entity (`NetBaseline::foundFrom`). Of an entity that a client has from a file, of the loaded world or a spawned prefab, it may have any component, so it is told which of them the entity lacks. So someone who joins is told the whole world, and a world where nothing moves sends almost nothing. A snapshot is one packet: the connection's own entity is chosen first, in every one, then what was never sent or longest ago, and what does not fit waits for the next. Of what was never sent, first goes what the client's file does not have, such as the other players, so who joins a large world has them at once. Going by what was confirmed longest ago would send the same ones for a whole round trip while the others wait. An entity with no room beside the connection's own would wait for ever, so the server's log names it (`NetSnapshotStats::tooLarge`). An entity's end is said in each snapshot until it is confirmed, and by then the slot can have a new entity. So the end also says since which tick every snapshot has said it beside that one, and a client that took one of them leaves the new entity alone (`NetBaseline::Lost`). While the server's time stands, all its snapshots have one tick, so the new entity waits until the end is confirmed. How precisely each field is sent is in `net/wire/quantize.h`, and what each may hold is the physics' own range (`MAX_EXTENT`, `MAX_SPEED`). **Zero is exact for every signed field** (`Network::toSigned`), as an inexact zero would make every resting body drift.

One rule says which entities are never sent: `netSilence`. A server applies it once for each round of snapshots (`NetSilenceMap`). A client goes by it too: what the server never tells of, the client moves itself (`movesAtEachEnd`), and nothing else but what it predicts. So each thing has one mover at each end (`NetSession::simulates`). The parts of a prefab in the loaded world are sent as the rest of it is, as they have the same slots at both ends. Those of a prefab that was spawned have no such name, so both ends put a `NetLocal` on them (`runPartsAtEachEnd`). When one of the game's replicated components lands on such an entity, `NetSilenceWatch` reports it once, on every end, in the frame it is added. The engine's own types are not reported, as a static floor is left out on purpose (`isEngineNetType`).

**The weather goes in the header** (`SnapshotHeader::weather`), as the one change that it is on (`WeatherCourse`): from which weather to which, and when it began. Each end works out the weather of any moment from that. The snapshots say it until the client has confirmed one that did, and then only that nothing has changed, in one bit. The client takes it as the snapshot arrives, before the moment it draws.

## How much is kept

A session runs from 4 to 480 ticks a second, so nothing that stands for a time is written as a count of ticks. `net/latency/timing.h` works each count out from the tick rate and the project's `maxLag`:

| What | How much |
|------|----------|
| commands that wait at the server | from `queueLeast`, the next tick's and those of one lost packet, to `queueMost`, `NET_QUEUE_SECONDS` more |
| what a client draws behind the server's clock | `NET_SNAPSHOTS_BEHIND` snapshots, the one to come and one that is lost, or more when they come unevenly |
| commands, players' poses and unconfirmed snapshots | `historyTicks`: `maxLag`, and what the two rows above add to it |

## Commands

Each command packet carries every command that the server has not yet heard, the newest first, as far as it has room. A press lives in one command only, and asking for a lost packet again would bring it after its tick. **A client runs its own tick on the command as the wire rounds it** (`asSent`), so both ends run the same one, and the rounding alone never makes a client run a tick again.

The server runs one command in each tick, in order, and none twice (`NetCommandBuffer`). When none has come, it repeats the last one without its presses, and after `queueMost` repeats without its movement too. The command that comes too late still gives its presses. When more than `queueMost` have waited through every tick between two snapshots, it skips the oldest and keeps their presses. A burst that the next ticks run off skips none.

## Pacing

Two clocks that should run at one rate drift apart, and the drift shows as a queue of commands at the server that slowly fills or runs dry. Every snapshot says how low the queue was. The client then runs its ticks a little faster or slower, so that at least `queueLeast` always wait, and more when the readings spread (`NetPacing`). **Only how often ticks run changes, never their length.** The step is `Clock::fixedStep()` on every end, so a replay runs exactly what the server ran.

## Prediction and correction

A client runs its own character at once, and keeps where it was at each tick, with a hash of what else it predicts of it: the game's predicted types as the wire writes them, how often its body jumped, and its controller's stance and whether it coasts (`NetClient::predictedState`). A snapshot says both of the server's at one of those ticks. A difference in place that the wire's rounding can make is ignored (`NetClient::rounding`). Past that, or when the hashes differ, the server is right, and **every tick since is run again** ([Replay](#replay)). The way the body faces is not compared: a character turns by its command, which is the same at both ends, but a body that physics turns can face wrong on the spot until its place differs too. When several snapshots come in one frame, each takes back what the one before it corrected. So the newest decides, and the picture eases from where the player last saw it.

**A character on ground that moves is compared by its place on that ground.** This end draws a platform later than the server has it, so the two have the character at two places in the world, and both are right. So a snapshot says what moves and carries the player's character (`SnapshotHeader::ground`), and the client moves the answer along with that ground, to where the ground was drawn in the answered tick (`NetClient::readFromGround`). So does it with the bodies that the character pushes there. Under who stands on a loose body, such as a crate on a platform, the snapshot names what holds that one up, and nothing for a raft: the player's own end simulates the loose body itself. So others on a raft that moves are drawn behind their place on it, by as far as it goes in the lag. How high the character stands is the client's own, by as much as a lift goes in the longest lag (`NetClient::groundTravel`), as the lift turns here at another moment than there. In the air it stays as far from the server's place as when it left the ground, for as long as a jump lasts: whoever climbs or flies on does not come down there (`NetServer::followGround`). So a character is eased once, by as far as the ground goes in the lag, when it steps onto ground that moves or off it, and never while it rides. This holds for all that the server moves: a platform, an `Animation`, another character.

The picture does not jump. The difference becomes an offset that fades within a fraction of a second, and is in the scene only inside `NetSession::Drawn`. Each predicted body has its own, so a leased crate and the character pushing it ease together. A body that is further off than its own size and what it moves during the lag is drawn in its new place at once, as it was put there (`NetClient::easedMost`), and so is one that the server made jump (`Rigidbody::teleports`). With the count travels the way `teleport` or `instantiateShared` faced the body (`teleportFacing`), as a game may turn the body to its player's look from the same tick on: the look has to turn first, and only the player's end holds it. Only the place is eased: a corrected turn shows at once.

Only the `Transform`, `Rigidbody` and `CharacterController` of what this end predicts, and the game's predicted types as the wire writes them, survive the reading of a snapshot (`NetStateCopy`). `Collider` does not replicate, so a character that began or ended a crouch within the last round trip can be predicted wrong.

## Replay

A tick that is run again must depend on nothing but the world and the command. `System::isReplayed()` says which systems run in a replay: `BehaviorSystem`, `PhysicsSystem`, `CharacterControllerSystem` and `WaterSystem`. Animation does not, because a clip moved on twice would be a tick ahead, and a marker passed twice would play a footstep twice. `RagdollSystem` does not, as both ends pose the bones for themselves.

A replay leaves out three things: **`EventBus::flush()`**, which would deliver this frame's events twice, **`InputMap::beginTick()`**, as the session hands over the original command, and **contact events**. A body that this end does not decide about cannot be moved during it. Only what carries the player's character, and who else stands on that, goes back to where it was drawn in each of these ticks (`NetClient::placeGround`). State that does not replicate, such as a behavior's members or animation, is not set back. A `CharacterController`'s memory between ticks is: the client keeps its own after each tick it predicted, and a replay starts from that of the answered tick, with the server's answer over it and the settings as they are now (`NetClient::answeredController`). Its walk is the one the answer's body gives (`CharacterController::walkOf`), as the physics step runs it before the controller does.

**A predicted tick's clock.** Each snapshot names the newest command the server ran and the tick it ran it in. Counted on from that pair, a client's tick reads `worldTime()` as the server's tick that runs its command, the first time and in a replay alike (`NetClient::serverTickOf`).

## Leasing

A client also simulates the bodies that its character touches, and what those touch. Without that, a crate it pushes would be predicted as a wall. These bodies are leased: `PhysicsSystem` reports them in each tick (`NetSession::lease`), by following the tick's contacts and joints from the character. It does not go on through a body that cannot move, or the floor would lease the whole world. It does not go on to another character. It leases only bodies that the server tells of, as the client already runs the rest. A lease ends a moment after its last report (`LEASE_SECONDS`), and a leased body is corrected together with the character.

A body that is leased goes on from the moment drawn. The next snapshot brings its place, its motion and its predicted types to the newest that the server has said, and it eases there. Unless it sleeps, the ticks since then run again for it, as they do for the character. A snapshot leaves out what has not changed, so the client keeps with each lease what the server says of the body at the tick drawn (`NetClient::Lease::shown`), and reads the snapshots that still wait and the new one onto that. Once the lease ends, the body goes back to it and is drawn from its track again. A body whose end is already heard is not leased.

## Interpolation

**What the client does not predict is shown whole at one moment, the tick drawn.** A snapshot is read whole as it arrives, onto no world, and refused if that fails, so that what is shown later is sound (`outlineSnapshot`). It then waits until the drawn clock comes to its tick, and is read into the world: first the ends, then the entities it makes, all of them before any component is read, as two can name each other, and then the components (`NetClient::show`). After a hitch every snapshot that is due is shown in one frame, in order. What waits came within the delay, so the wire bounds it.

Three things are taken from a snapshot as it arrives. What this end predicts is read at once (`NetClient::readPredicted`): when the snapshot is shown, its own entity is left out, and what is said of a leased body goes to its lease. If the server ended it, it ends at once too, and what still waits for it is struck out. Each pose goes to a track, by the server's slot, as an entity can have poses here before it is made. And the assets of a spawned prefab are loaded, so that they are there by its tick.

What the client does not own is drawn between two poses that the server sent (`NetInterpolation`). Both ends' clocks run on real time, so the client knows the server's by the newest tick it heard and the time since, and draws the world at a delay behind it. A late snapshot moves that clock by a snapshot's interval, and the drawn clock closes such an error at most a tenth faster or slower than real time (`NetInterpolation::MAX_DILATION`), which is not seen. After a silence it closes the same share of what it owes in the same number of snapshots, and it never runs back. It never goes past the newest pose, so when no packets come the others stand still. In a new world it stands at the first tick heard until the delay has passed, so the first snapshot shows at once, and the loading screen waits for it (`NetSession::awaitsSnapshot`). Two poses with a jump between them (`Rigidbody::teleports` differs, or `NetJumps` of what is no body, or another entity took the slot) are not blended: the earlier is drawn until the later one's tick (`SampleTrack::poseAt`), and a shot's rewind reads them alike.

## The connection

A packet is never sent again. A message goes along in every packet that has room for it until the other end has acknowledged it. Snapshots and commands are sent at fixed rates by the wall clock (`snapshotRate`, `NET_COMMAND_RATE`), and at most one a frame, so a slow frame never ends in a burst. A server whose time stands goes on sending, several snapshots of one tick, so that a client that joins then gets the whole world too.

A join begins with a Hello. It carries fingerprints of the replicated types, of the project's version and actions (`NetGame::fingerprint`) and of the scene that was loaded, and the tick rate (`HelloBody`). Before those, vkmNetwork checks that both ends speak the same protocol (`NET_PROTOCOL`). The server answers with a Welcome, and sends no snapshot until the client's first packet after it. If the client stands in another scene, the server first tells it which one to load, as at a change of scene (`WorldBody`), and sends snapshots once it plays there. A join that the game gives nothing to drive is declined, but not before the world's first tick: until then a menu can still send the server on, and a client without an answer asks again. A player for whom the game has nothing in a new world is told so (`NetMessage::Declined`) before the goodbye, which carries no reason.

**A server holds every seat's commands of the longest frame**: `maxPlayers` times `NET_COMMAND_RATE` datagrams a second, for `Config::MAX_FRAME_ACCUMULATOR` seconds, and it reads no more than that in one frame. It asks the system for room for them. Linux gives a socket at most `net.core.rmem_max` bytes. Where that is too few, what comes on top in one long frame is lost as if on the way, and the server's log says once, at Info, how much it asked for, what it got and `net.core.rmem_max`.

**Seats.** Everything about a player is made when they join and destroyed when they leave: the connection, the baseline and the command queue. State left over would describe changes to a world that the next player never held.

**What a seat drives** is said in every snapshot, by its slot, and nowhere else. So a join, a new world and `letDrive` are one case: the client takes the entity that the newest snapshot names, and takes it anew when a snapshot says the end of the one that had the slot. A count goes along (`SnapshotHeader::driveGeneration`), as a new entity can have the old one's slot, and each command packet says which count it was made for. The server takes the input out of what was made for another (`NetCommandBuffer::clearInput`), and the client out of the commands it has yet to hear of, but neither drops a command. So the queue stays as long as it was, and both ends run the ticks between on the new entity alike. The client has no prediction of it at those ticks, so the first answer runs them again from the server's state, and draws the entity easing there from where it was.

The entity before goes back to what the server says of it. The client keeps that for its own entity as it does for a leased one (`NetClient::Prediction::answered`), as the server only says again what changes.
