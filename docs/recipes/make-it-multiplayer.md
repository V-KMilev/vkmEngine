# Make it multiplayer

This recipe turns a game for one player into one that several people play over a network. A server decides what is true, and each player's computer shows it without waiting. Read the first part before you write much gameplay, because it is easier to follow these rules from the start than to add them later.

Paintball is a small game made this way. `vkm new arena -t paintball` copies it.

1. **Move the world only in the tick.** Everything that others can see changes in `onFixedUpdate`, by its `dt`. `onUpdate` only shows things.
2. **Ask before you act.** A behavior runs on the server and on every player's computer, and asks which one it is on. When you play alone, the first and the last are always true:

| Before | Ask |
|---|---|
| moving something, or changing its speed | `isSimulated()` |
| using the camera or the cursor for the player's character | `isMine()` |
| showing this player's numbers, on a HUD or in a menu | `net().localEntity()`, null on a server |
| deciding something that all share: a score, a door, a winner | `isAuthority()` |

3. **Make the player a prefab,** with its `CharacterController` and its behaviors. In the scene, put a few empty entities where players may start, such as `Start 1` and `Start 2`, turned the way a player should look from there. To put a player back at one, call `teleport`, so that every end shows a cut and not a slide.
4. **Say how many can play,** in `project.json`: `"maxPlayers": 4`.
5. **Say what a player is.** The engine calls `vkmSetupNetwork` in your module, and then the function inside for each player who joins. What it returns is the player's to drive, and is destroyed when the player leaves. `Score` is [a component of your own](../script/using.md#where-a-value-lives), so the player gets it here, by code. `startPlace` is a function of yours, which finds a start with `findNamed(scene, "Start 1")` (`ecs/component/scene/name.h`):

```cpp
VKM_MODULE_ENTRY
void vkmSetupNetwork(GamePlayers& players) {
    NetSchema::replicate<Score>();
    players.onSpawn([&players](Scene& scene, ResourceManager& resources, PlayerId id) {
        const EntityId player = players.instantiateShared(scene, resources, "prefabs/player.json", startPlace(scene, id));
        if (player) scene.add(player, Score{});
        return player;
    });
}
```

6. **Share what cannot be worked out.** Places and speeds are sent already. Replicate the rest as causes, such as health, and not as effects, such as a health bar. Change such a value only where `isAuthority()` is true.
7. **Give each player their camera.** Put a `FollowCamera` on the scene's camera. The player's behavior then points it at itself, in `onUpdate` once `isMine()` is true: `get<FollowCamera>(camera()).target = entity();`.
8. **Play effects from a count** that the server raises, so that each comes exactly once for everyone ([Events and the network](events-and-network.md#play-an-effect-for-every-player)).
9. **Try it with two players** on this computer. One command starts the server and both games:

```sh
vkm run --players 2
```

10. **Try to break it.** Join in the middle of a round, leave while you carry something, and let two players reach for one thing in the same moment.

To play across computers, run `vkm serve` on one, and `vkm run --connect <its address>` on the others. In a game's menu, `net().host()` starts the game's own server and joins it, and `net().connect(address)` joins the address a player typed. The server starts in the first scene too, so if that is the menu, send it on ([Hosting from the game](../net/using.md#hosting-from-the-game)). [Networking in a game](../net/using.md) has every rule and its reason, and [Ship a game](ship-a-game.md) packs the server.
