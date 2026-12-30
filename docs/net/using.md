# Networking in a game

This page has the rules for a game that several people play together. It says how to start a server and join it, what a player is, what each computer may decide, and what is sent between them. Read it before you write gameplay for a networked game, as the rules shape every behavior in it.

The same programs run a game alone or together, and offline a behavior works as it does on the server. How the session works inside is [Inside networking](inside.md). Paintball is a whole game written this way (`examples/paintball/README.md`).

> The one idea: **one question decides who moves what.** `isSimulated()` is true for everything on a server and offline. On a client it is true for the character it plays, for what that character is pushing, and for all that the server [never tells of](#what-does-not-replicate), such as anything at or below a `NetLocal`. The engine asks it too, before it moves a body or plays an `Animation`.

## Running one

```sh
vkm serve [--port N]           # build, cook and host the game, with no window
vkm run --connect host[:port]  # join a game
vkm run --players 2            # a server and two games on this computer
vkm run                        # play alone
```

The programs behind these, with their own arguments, are in [The four programs](../app.md#the-four-programs).

`project.json` says how many seats the game has, one for each player, its port, and the longest lag that the session makes up for:

```json
{ "maxPlayers": 4, "netPort": 27750, "maxLag": 1.0 }
```

A player past the last seat is refused (`NetEnd::Full`), and a project with zero seats cannot be hosted. A port on the command line wins over `netPort`. `maxLag` is a round trip in seconds ([lag compensation](#lag-compensation)).

On Linux, a server for many players needs `net.core.rmem_max` raised. Without that, some of the players' input is lost in a long frame. Its log says once how much it asked for and what it got ([the connection](inside.md#the-connection)).

**The server only serves: it does not play.** It owns no entity, and every player is a client. To host and play on one computer, `vkm run --players N` starts a server and N players, and a game's menu starts one beside the game ([hosting from the game](#hosting-from-the-game)). The server opens no window and runs no system that only makes the picture. It runs every one that moves the world, so it moves it exactly as its clients do. **The editor never hosts or joins.**

## Hosting from the game

A menu hosts with `net().host()`. It starts the game's own server beside the game, on the same project, and joins it as its first player. The others join with `net().connect(address)`, where the address is as the player typed it, `host` or `host:port`. The port of both is the project's `netPort`, unless the address names another. Leaving the session, by `close()`, a lost connection or the program's end, stops that server. No frame waits for it to end, but the next `host` and the program's end do.

- **The server is the game's own program**: `vkm_server` in the engine's build, `<name>-server` in a packaged game. `vkm package` adds it to every game that [says what a player is](#what-a-player-is). Without it `host` answers false, as `NetEnd::NoServer`.
- **The join waits while the server starts**, up to `NET_LOADING_SECONDS`. If the server ends, the session ends as `NetEnd::ServerEnded`, and the server's own log says why.
- **Only a game that is played starts one.** A server refuses and goes on serving, and the editor never hosts.
- **Host and join from any scene.** A player who stands in another one than the server is told to load the server's. One who stands in the same one keeps it as it is, as the two ends compare the scene's file and not what became of it. So what this computer changed in it before, by playing it offline, stays changed here alone, but for the components that [replicate](#what-replicates): load the scene again first.
- **A join never waits for the address.** It is found on a thread of its own, a host name by the system's lookup, which can take seconds, and numbers by reading them, while the session is already a `Client` that joins and `describe()` says "looking up". A name that no lookup finds ends the session as `NetEnd::NoAddress`, `Disconnected`, as a server's refusal does. The system says how long a lookup may take. `close()` drops one, and the game can quit in the middle of one.
- **A join that no server answers ends by itself** after `Network::TIMEOUT_SECONDS`, as `NetEnd::NoAnswer`. A server that falls silent once it let this computer in ends the session as `NetEnd::ServerSilent`. When the game here is the one that stood still for so long, as on a computer that slept, the server lets it go, and the session ends as `NetEnd::GivenUp` once it runs again.
- **The menu asks how the join went.** `net().isPlaying()` is true from when the server lets this computer in, and `net().isDisconnected()` once the join has failed or the session is lost. `net().ending()` says why, also after a `host` or a `connect` that answered false, and `toString` puts it in words. Ask in `onRealtimeUpdate`, because `onUpdate` does not run while a menu pauses the game.

**A game whose first scene is a menu sends its server on.** The server starts in the project's first scene, as the game does. A menu has no character to give, so every join would be declined there (`NetEnd::Declined`). A behavior of the menu sends the server on to the level, and whoever joins is told to load that:

```cpp
void onStart() override {
    if (net().role() == NetRole::Server) loadScene("scenes/arena.json");
}
```

## What a player is

The game says what a joining player gets, in a function of its module that the engine calls by name:

```cpp
VKM_MODULE_ENTRY
void vkmSetupNetwork(GamePlayers& players) {
    players.onSpawn([](Scene& scene, ResourceManager& resources, PlayerId id) -> EntityId {
        return /* the entity this player drives, or a null id to refuse */;
    });
}
```

Add the game's own components there too, such as `scene.add(player, Score{})`, as [no prefab holds one](../script/using.md#where-a-value-lives).

When the player leaves, what it drives by then is destroyed. A game that has more to undo, or whose characters stand in the scene and wait for the next player, gives `onSpawn` a second function, which is called in place of that:

```cpp
[](Scene& scene, ResourceManager&, PlayerId id, EntityId entity) {
    /* entity is what the player drove by then, or null when it drove nothing */
}
```

`GamePlayers` (`system/script/game_handles.h`) holds only what this needs: `onSpawn`, `instantiateShared`, which builds the player's prefab on every end, `isDriven`, which says whether another player has a character that stands in the scene, and `carried<T>()`, the state a behavior carries from world to world ([carried state](../script/using.md#carried-state)). It lasts as long as the callbacks, so they may keep a reference to it. Without the function a project is for one player, and `vkm_server` refuses to serve it. Returning a null id refuses the join (`NetEnd::Declined`). That is how a game says "the match has started".

**Offline, the same callback seats the player at this computer**, as `FIRST_PLAYER`, the number that a server's first player has too. It is called once for each world, before anything in the world starts. A world for which it returns a null id, such as a menu, seats no one. When a session opens in that world, the player leaves it as any player does, and is seated again once the game plays offline. So one game's code serves both: offline is a server with its one player at the keyboard. What only a game played alone needs, a behavior makes in `onStart` after it has asked `net().isOffline()`.

**A new player looks the way you put them.** The `FollowCamera` that starts to follow their character turns to face as `instantiateShared` or `teleport` put it ([Cameras](../render/using.md#cameras)), whichever way the character has been turned since.

**A player stands in the world before they see it**: behind the splash, when the game was started with the server's address, and behind the loading screen, after a change of scene. The server cannot know when their screen lifts. Where something could hurt them, let their computer send a [message](#messages) once `isCovered()` is false, and let the server spare them until it comes.

## Another entity to drive

The spawn callback gives a player its first entity. `net().letDrive(player, entity)` gives it another during play, on the server and offline. That player's computer then predicts the new one as it did the first. The one before stays in the world, driven by nobody, until the game destroys it or gives it out again.

`player` is the number that the spawn callback was given. `net().playerOf(entity)` gives it for what a player drives.

**A respawn as a new character.** To put the same one back, `teleport` is enough ([a jump is a cut](#predicted-state)). In a behavior of the character, where `Life` is a component of the game's own:

```cpp
void onFixedUpdate(float) override {
    if (!isAuthority() || get<Life>().health > 0) return;
    const PlayerId player = net().playerOf(entity());
    const EntityId next   = instantiateShared(soldier, startPlace(scene(), player));
    if (!next) return;
    scene().add(next, Life{});
    net().letDrive(player, next);
    destroy();
}
```

The player's camera goes over to the next one and looks the way `startPlace` puts it, as the old one is destroyed. When the old one stays, as a body that lies there, the camera keeps its look, so turn it as you point it there: `get<Transform>(camera()).rotation = *get<Rigidbody>().teleportFacing;`.

**A kart that is entered and left.** `Kart` is a component of the game's own that holds the `driver`, the character that got in. It need not replicate. In a behavior of the kart, which adds it in `onStart`:

```cpp
void enter(EntityId character) {
    get<Kart>().driver = character;
    net().letDrive(net().playerOf(character), entity());
}

void onFixedUpdate(float) override {
    Kart& kart = get<Kart>();
    if (isAuthority() && kart.driver && pressed("Use")) {
        net().letDrive(net().playerOf(entity()), kart.driver);
        kart.driver = {};
    }
    if (isSimulated()) steer(axis("Move/Right"));
}
```

- **Input made for one entity never reaches the other.** The press that enters the kart does not also leave it. A key that stays down counts for the new entity from the first tick that the player's computer ran on it.
- **A player whose entity is destroyed drives nothing** until the game gives it another, at once or three seconds later. On that computer `localEntity()` is null and `isMine()` false everywhere in the meantime. The log says so once for each player, at Info, as a game may have forgotten to.
- **`isMine()` changes during play.** A behavior that points the camera at its entity does it in `onUpdate`, whenever `isMine()` turns true, not once at its start. Nothing is repeated there, while what a repeated tick creates, such as a weapon in view, is destroyed at the end of that tick.
- **An entity has one driver.** A player who drove it until then drives nothing. `letDrive(player, {})` lets a player drive nothing. A player for whom the spawn callback returns what another drives gets no seat, and an error says so.
- **Let a player drive only what replicates.** An entity that [does not](#what-does-not-replicate), such as a part of a prefab that was made in play or a character with a `Camera` on it, is never corrected for the player who drives it, and no one else sees it move. So a character's camera is an entity of its own. The server's log warns of such a drive once for each player. For a spectator who drives a camera it is as it should be.
- **When a player leaves, what the player drives by then is destroyed**, here the kart. So a game with karts gives `onSpawn` its second function. It is given what the player drives and decides instead: where that is a kart, it destroys the `driver`, and the kart stays.

## The five questions

A behavior asks them by a plain call, so a behavior for many players reads like one for a single player:

| Ask | When | Offline |
|-----|------|---------|
| `isSimulated()` | before writing a transform, a velocity, anything the world can see | always true |
| `isMine()` | before using the camera or the cursor for this entity, or playing what its own player alone should hear | true for the seated player's entity; for everything where none is seated |
| `command()` | instead of reading the device inside a fixed update | the local command, where `isMine()` is true |
| `isReplaying()` | before something of your own that should happen once, such as counting a shot or sending an event, as a corrected client runs a tick again; the calls that play, wait or make something ask for you, and so does `net().send` | always false |
| `isAuthority()` | before deciding what is shared - a score, a door - or `instantiateShared` | always true |

The first three take another entity too, as in `input().pressed(command(player), "Fire")`.

**A part of what a player drives is the player's.** A gun in its hands gets the player's keys, `isMine()` is true for it on that player's computer, and `net().rewind(entity())` judges its shot for the player. That holds for each part that every end has for itself: all below the root of what [`instantiateShared`](#spawning) makes, and what is at or below a `NetLocal`. In a character that stands in the scene the server tells of the parts, so give the gun there a `NetLocal`. What the server tells of is a thing of its own: a character that sits in a kart does not get the kart's keys. A tick that is run again leaves the parts out, so let the player's own behavior change what is [predicted](#predicted-state).

**The behavior of a HUD, a menu or a save sits on an entity that no player drives**, so `isMine()` is false for it as soon as a player is seated. It goes by `net().localEntity()`, the entity that the player at this computer drives. That is null on a server, and while the player drives nothing. A server runs such a behavior too, so one that writes the player's file first asks `net().role() != NetRole::Server`. How many play (`net().playerCount()`) only the server knows, so a HUD that shows it reads a component that the server fills and [replicates](#what-replicates).

A server simulates every player and owns none. Offline every character is simulated, but only the seated one takes the keys. So in a scene with four characters one plays and the other three stand still, as a server leaves those that nobody took.

## Messages

A message is something a player says that must arrive, such as a move, a name or a choice in a lobby. It is a struct with a reflect block, and travels as a component does:

```cpp
struct PlayCard {
    int      card = 0;
    EntityId on;
};

VKM_REFLECT_BEGIN(::PlayCard)
    VKM_F(card)
    VKM_F(on)
VKM_REFLECT_END()

// on the player's computer
net().send(PlayCard{card, target});

// on the server, and offline
subscribe([this](const PlayerMessageEvent& said) {
    const auto play = said.as<PlayCard>();
    if (play && said.entity == entity()) place(play->card, play->on);
});
```

On the server each message arrives once, in the order its player sent it, as a `PlayerMessageEvent` (`net/net_events.h`). Offline a message comes back to the game at the next event flush, from the seated player and entity, so one handler serves both. **Messages go from a client to the server only.** The server answers in replicated components. Something the player holds from tick to tick is the command's payload, not a message ([input](../input.md#on-the-tick)).

- **`as<T>()` gives nothing for anything but a whole T**, as a player can run a program of its own: not for another type, for bytes that are missing or left over, or for an enum value without a name, a number that is not finite or text that is not UTF-8.
- **What the fields mean is for the game to check.** Here a player can name any number and any entity, so ask whether it holds that card, and whether `on` is something it may touch.
- **An `EntityId` arrives as the server's own entity.** It arrives as none when only the player's computer has it. One that is gone at the server arrives as none too, or as an entity made there since, so ask what it is. Of a prefab that was built during play, name the root: its parts arrive as none.
- **A message outlives a change of scene.** One sent in the last moment of a round arrives in the next, from the player's new entity, and an entity that it names can be another one there. So put the round in it where that matters.

## What replicates

The engine sends `Transform`, `Rigidbody`, `CharacterController` (`grounded`, `jumping`, `airborne`, `stance` and `coastVelocity` only), `Ragdoll` (`active` only), `NetSpawn` and `NetJumps` (`registerEngineNetTypes`). A project adds its own types in `vkmSetupNetwork`, and only there:

```cpp
NetSchema::replicate<Health>();
```

The type's reflect block names it and lists the fields that travel. A list (a `std::vector`, but not of `bool`) travels element by element, up to its first `MAX_LIST_ELEMENTS`, and a string up to as many bytes. To send less than every field, give the type a codec of its own (`NetSchema::replicate` says how). Two builds whose fields differ refuse each other. A type with a codec is compared by its name alone, so two builds whose codecs differ are not told apart.

**An `Animation` plays on the server**, and the clients see where it moves its entity. So start and stop it where `isAuthority()` is true: at a client its `playing` and `time` stand still. Only on what [does not replicate](#what-does-not-replicate) does each end play its own.

**The [weather](../weather.md) is the server's**, with no type to register. Of the other settings of a scene nothing is sent: each end has them from the scene file.

**An effect that the server counts.** To play an effect at every end, let the server raise a replicated count, and play the effect when a `CountWatch` (`net/replication/count_watch.h`) sees it rise. Do not play it whenever the value changes: a client's behaviors start before its first snapshot, so they would take the count so far as news. For the same reason only the server gives the component. It does so in `onStart` and not at the first effect, which would not play then, as the first count that a `CountWatch` sees is no rise. If a main menu lies over the scene that the server plays, give it in `onUpdate` instead, which does not run while the menu pauses the game: that world starts offline, where `isAuthority()` is true, and a join keeps it and its count. The count can rise by several between two looks, when a frame is slow or packets are lost, and `rise()` says by how many. If each one needs data of its own, keep a list of the latest few beside the count.

## When it shows

A client draws the server's world a moment late, so that it knows a pose on both sides of what it draws (`NetSession::renderDelay`, in ticks). **Everything the server says of an entity shows in the frame that draws its tick**: its pose, its components, one that was taken off, and its beginning and end. So a shot shows with the pose it was fired from, and a ball ends in the frame in which its splash begins. Only what this computer predicts, its own player above all, is told at once. A game does nothing for this, but three things follow:

- **What your own player goes by belongs on its own entity**, or is given as a `worldTime()`. A state of the round that stands on another entity is told a moment late, and the player would be predicted by the old one until then.
- **A pickup that your own player takes ends on its screen after that moment.** Hide it in the behavior that takes it, if it must go at once.
- **An entity that your own player's component names can be null for that moment**, while the server has made it and this end has not.

## Predicted state

On the entity that a player drives, the player's computer predicts `Transform`, `Rigidbody` and `CharacterController`. Any other replicated component there is overwritten at each snapshot with what the server held a round trip ago, so a cooldown or a count would step back. Make such a type predicted:

```cpp
NetSchema::replicate<Ammo>(NetSchema::Predicted);
```

The player's computer then keeps its own value on what it simulates, takes the server's when the two differ, and runs the ticks since again from there, as it does for movement. A shot takes its round at once, and a reload that the server refused is taken back. For that:

- **Change it in fixed ticks only, from the command and from what is predicted**, so that a tick run again decides alike. What the player cannot foresee, such as a hit taken, is the server's alone.
- **Give it to the entity at every end**, as by `getOrAdd<Ammo>()` in `onStart`, so that the first snapshot finds it there. Adding or removing it later is predicted as a change of it is.
- **It travels field by field**: a predicted type has no codec of its own.
- **To act by the clock, read `worldTime()`.** In a predicted tick it is the time at which the server runs that tick's command, so a round's edge falls on the same tick at both ends. Keep such a time in a `double`: once the server has run for days, a `float` no longer tells one tick from the next.
- **To draw at random, as a shot's spread, seed a `Math::Rng` by `worldTick()`**, which in a fixed tick is the same number at both ends. `command().tick` is not: each end counts its own. Give the `Rng` the player's number as its stream (`net().playerOf(entity())`), or two who fire in one tick draw alike.

**A jump is a cut.** To put an entity elsewhere, as at a respawn, call `teleport` where `isAuthority()` is true. Every end then draws it there at once, the player who drives it too, and that player's look turns the way the body was put to face. An `Animation` that starts, or whose loop jumps back, is drawn so too. A `Transform` written without it slides across, as a correction does.

## What does not replicate

**Replicate causes, not effects.** What every end can work out from what is already sent must not be sent too, or two things would write it. So the engine does not send:

- **The bones of a ragdoll that is off.** Each end poses them from the clip it plays. `Animator` does not replicate, so let the game pick the clip from replicated state.
- **A static body**, and **a fixed mesh without a body**. Both ends read them from the same scene file. A body that your code makes `Static` during play is still sent, so every end has it where the server stopped it.
- **Anything at or below a `NetLocal`**: what every end works out for itself, such as scenery that moves by the clock. Move it by a behavior's `worldTime()` and every end moves it alike.
- **What a behavior makes with `spawn`, `instantiate` or `instantiateOn`**, such as a spark or a mark, as they put a `NetLocal` on it. What every player should see is made by [`instantiateShared`](#spawning).
- **A camera or a `UICanvas`, and anything below it.** Each end has its own view and its own screens for its own player, so neither needs a `NetLocal`.
- **A `CharacterEye`, and anything below it.** Each end moves it with the character's stance, which is sent.
- **Who is whose parent.** A `Transform` is sent as it counts from the parent, so every end must give the entity the same parent. Replicate a component of your own that names the parent, and let a behavior call `setParent` at every end when that changes ([hierarchy](../ecs/hierarchy.md#changing-it)).
- **What `instantiateShared` makes below the root**, as it puts a `NetLocal` on each part there. Every end builds the parts from the same file, and then moves them for itself: a body among them falls and swings there, and its `Animation` plays from that end's own start. So players can see them differently. What all must see alike stands in the scene, where the parts of a prefab are told of as everything else is, or is the root of a prefab of its own.

If you put one of the game's replicated components on such an entity, an error says so once, on every end and in the editor. The server would change the component, and no client would ever hear of it.

## Spawning

A behavior's `instantiateShared(prefab, at)` builds a prefab on the server and on every client, also on those that join later. Offline it builds it here. An entity that needs no prefab, as it only holds replicated components, is the server's `scene().createEntity()`. **There is no despawn call**: destroy the entity, and the clients drop it too. The prefab must lie inside the project, because a client opens the path that the server names.

## Changing scene

A server that loads another scene (`BehaviorBase::loadScene`) takes its players along. It calls the spawn callback again for every seated player, in the order they joined. Each keeps the same number, and each client loads the scene it is told. The path must name a JSON file inside the project; for a world without one the server lets every player go (`NetEnd::ServerClosed`). A player whom the callback gives nothing in the new world is let go, and that player's session ends as `NetEnd::Declined`, as a join that is refused does. Whoever joins from another scene is told which one to load.

A client that cannot load the scene loses the session, as after a lost connection ([limits](#limits)). A client that loads a world of its own, as a menu's Quit does, leaves the session and plays offline.

## Lag compensation

A player aims at what the screen shows, which is a moment already past. On the server, `NetSession::Rewind` puts every other player back where the shooter saw them, for one query:

```cpp
{
    const NetSession::Rewind rewound = net().rewind(entity());
    if (const auto hit = cast(origin, Math::computeForward(command().view), range)) { ... }
}
```

Ask inside the braces and act outside them: at the closing brace everyone is put back. Offline and on a client it does nothing. Only the players' own entities are moved, not their bones or anything else, but for one case. **A shooter who rides moving ground is put back with it**, as their screen shows both where they were then. This holds for who stands on the ground: a shooter who is a child of what moves, as in a seat, is not put back with it. So work out inside the braces where the shot starts, or it starts beside the shooter by as far as the ground has gone since.

**A shot that takes time to get there is asked for in every tick it flies**, a stretch of its way at a time, each under a rewind of its own. A rewind goes by the command that its tick runs, so the others stand where the shooter sees them by then: who leads a runner on their screen hits them, and who is behind cover by then is not hit. The same flight at the shooter's own end finds the same strike, so it shows at once. Paintball's `Ball` flies so (`examples/paintball/src/ball.cpp`).

**`maxLag` in `project.json` is how long a round trip the session makes up for.** Up to it a shot is judged where the shooter saw the target, and a player's own character is corrected. A player with a longer one plays on: the shots are judged at the oldest poses kept, the character is no longer corrected, and the log says so once. A longer `maxLag` lets a slow player hit others longer after they took cover.

## The handshake

A client can join only a server that runs the same game: the same `version` and `tickRate` in `project.json`, the same actions there (in any order), the same replicated components, and the same file of the scene that the server is in, with the prefabs placed there. Whoever stands in another scene is told to load the server's, and is compared then. Any difference ends the join as `NetEnd::OtherBuild`, and so does a server of another engine. Each end logs what it has, the server for the first such join alone. Packets are neither encrypted nor signed.

**Raise `version` with every build that you give to players.** A client moves its own character ahead of the server, with the numbers and the code of its own copy. If those differ from the server's, that player is pulled back at every step. The session does not compare the code. It compares the version, and two copies with different ones never play together. A prefab that is spawned during play, such as the player's own, is compared as a client builds it: where the file is another one than the server's, that player plays on, and an error in their log names it once.

## Limits

- **After a lost connection the world stands still.** The session is `NetRole::Disconnected` until the game joins again or plays offline, in a world of its own that it loads or in this one after `close()`. `isDisconnected()` says so, and `ending()` says why, also for a join that was refused (`NetEnd`). What to show the player is up to the game.
- **At most 64 players in a game** (`Config::MAX_PLAYERS_PER_GAME`), **and from 4 to 480 ticks a second** (`Config::MIN_TICK_RATE`, `Config::MAX_TICK_RATE`). A session works alike at every tick rate in that range.
- **A player's commands wait at the server at most `NET_QUEUE_SECONDS` longer than the next tick and a lost packet need.** It is a design number of the wire, and trades input delay against replays: every player's input is delayed by up to that much, and a shorter wait skips more commands on a link that loses or bunches packets, each skip a correction that the client replays. A skipped command keeps its presses.
- **A message is at most `Network::MAX_MESSAGE_BYTES` bytes as it travels**, four of which say its type. `send` logs a larger one and answers false.
- **A component is at most `MAX_COMPONENT_BYTES` bytes as it travels.** A larger one is not sent, and the server's log names it once.
- **An entity and what the player drives fit in one packet**, with all their components: together `Network::MAX_PAYLOAD` bytes, less a short header. An entity too large for that is not sent to a player who has none of it yet, and the server's log names the first one. Shorten its lists, or spread them over more entities.
- **A position is sent to the millimeter, within the physics' world**: `Quantize::WORLD_EXTENT` (vkmPhysics' `MAX_EXTENT`) from the origin along each axis. A speed and a spin are sent within the physics' `MAX_SPEED`. A value past its limit is sent as the edge, and a warning says so once.
- **An entity in a slot past `SlotAllocator::MAX_CLAIMED_INDEX`** (about four million) is not sent, as a client makes none there. An error says so once.
