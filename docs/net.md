# Networking

This part lets several people play one game together, each on their own computer. One computer is the server: it decides what is true, and tells the others. Read this page before you make a game for more than one player, or before you change what is sent.

## The ideas

- **The server decides, and does not play.** It is a program of its own without a window. Every player is a client that joins it. A game can also start it from its menu, beside itself, and join it.
- **A session** is one such game, from the moment a server opens it, or a client asks to join it, until it ends.
- **A client predicts.** Your own character moves the moment you press a key, without waiting for the server. When the server later says that it went another way, the client goes back and runs those ticks again. A component that the game marks as predicted, such as the balls left in a gun, is predicted the same way.
- **Everything else is shown a little late.** A client draws the other players between two places that the server sent, so they move smoothly even when packets are late or lost.
- **A command** is what one player did in one tick. Clients send commands, and never results, so a player cannot simply claim to be somewhere else.
- **A snapshot** is the server's answer: the parts of the world that this player has not been told of yet.
- **A component replicates** when you say so, once, with `NetSchema::replicate`. You send what a thing is, such as its health, and not what follows from it, such as its health bar.
- **A message** carries something that must arrive exactly once, such as a move in a board game. It goes from a client to the server.
- **Playing alone is the same game.** Without a session, your computer is the server and its one player at once. So a game is written once, and asks five questions such as `isSimulated()` and `isMine()` where the answer matters.

## A game together

The server loads the project's scene and waits. A client asks to join. The server checks that both play the same game, gives the client a player number, and asks your game which entity that player drives. A client that is in another scene is told which one to load.

From then on each end runs the same ticks at the same rate. In each tick a client runs its own character from its command, and sends the command. The server runs that command in its own tick, and several times a second sends each client a snapshot with the newest of its commands that it has run. The client compares, and corrects itself if it has to. What it does not run itself it draws a moment late, everything that a snapshot says in one frame ([When it shows](net/using.md#when-it-shows)).

This works because the same tick from the same world always gives the same result. It is why gameplay runs in ticks, and why a tick must not read the frame, the clock on the wall, or a key.

## What it talks to

- **[script](script.md)** is where a game decides what each player may do, with the five questions.
- **[input](input.md)** makes the command of each tick.
- **[physics](physics.md)** runs the predicted ticks again, and says which bodies a character is pushing.
- **[core](core.md)** runs the session's steps at the start and at the end of each frame.
- **[io](io.md)** builds the prefabs that the server spawns, and loads the scene it moves to.
- **[app](app.md)** has the server program, and the way to join from the command line.
- **[modules](modules.md)** has vkmNetwork, which carries the packets: connections, lost packets, messages.

## Go deeper

| To | Read |
|---|---|
| Turn a game into one for several players | [Make it multiplayer](recipes/make-it-multiplayer.md) |
| Know every rule a networked game follows | [Networking in a game](net/using.md) |
| Change how commands, snapshots, prediction or the joining work | [Inside networking](net/inside.md) |
| Know how a packet travels and what happens when one is lost | vkmNetwork's own guide, `modules/vkmNetwork/docs/how-it-works.md` |
| Read a whole game written this way | Paintball, `examples/paintball/README.md` |

## Where the code is

- `src/engine/net/` holds the session: open `net_session.h` first, which has every question and what each end may ask for. `net_server.h` and `net_client.h` are its two halves.
- `src/engine/net/wire/` says what travels and how small it is made. `schema.h` has `NetSchema`, where a component is made to replicate.
- `src/engine/net/replication/` writes and reads snapshots.
- `src/engine/net/latency/` hides the delay: commands, pacing, drawing others late, and judging a shot at the moment it was aimed.
- `src/engine/ecs/component/net/` has the components: `NetLocal`, which keeps an entity off the wire, and two that the engine adds, `NetSpawn` on what the server spawned and `NetJumps` on what was put elsewhere at once.
