# Events and the network

How to tell other parts of the game that something happened, and how to share a value or an effect with every player of a network game. Each answer is the few lines that a behavior needs, and [Recipes](../recipes.md#before-you-copy) says what the names in them stand for.

## Tell the rest of the game

An event is a plain struct. One behavior sends it, and any other hears it, without knowing who sent it:

<!-- snippet: ../../examples/light_the_town/src/lamp.cpp -->
```cpp
    events().emit(LampLit{entity()});
```

The one that listens asks for it in `onStart`, and the type of the argument says which event it wants:

```cpp
subscribe([this](const LampLit& e) { countLamp(e.lamp); });
```

`emit` calls every listener at once. `enqueue` in its place lets it wait a little ([Events](../core/events.md)).

## Share a value with every player

Make [a component of your own](../script/using.md#where-a-value-lives), name it once in `vkmSetupNetwork`, and let the server alone add it and change it. Every player then sees it ([What replicates](../net/using.md#what-replicates)):

```cpp
NetSchema::replicate<Health>();                 // in vkmSetupNetwork
if (isAuthority()) getOrAdd<Health>();          // in onStart
if (isAuthority()) get<Health>().hp -= damage;  // where it is decided
```

## Share a value that the player changes at once

A value that the player's own presses change, such as the balls left, would step back at each snapshot. Make it predicted, and give it to the entity at every end, such as by `getOrAdd<Ammo>()` in `onStart`. Change it only in the tick, while `isSimulated()` is true ([Predicted state](../net/using.md#predicted-state)). Paintball's balls:

<!-- snippet: ../../examples/paintball/src/module.cpp -->
```cpp
    NetSchema::replicate<Paintball::Ammo>(NetSchema::Predicted);
```

## Play an effect for every player

Count the event in a component that replicates, and let each computer play the effect when the count rises. A player who joins later does not hear what happened before:

```cpp
Engine::CountWatch m_heard;                               // a member of the behavior
if (isAuthority()) getOrAdd<Tally>();                     // in onStart
if (isAuthority()) ++get<Tally>().count;                  // where it happens
if (const Tally* tally = tryGet<Tally>(); tally && m_heard.rise(tally->count) > 0)
    playSound(click);                                     // in onUpdate
```

The first count that a `CountWatch` sees is never a rise, so the server alone gives the component, before the first event. With a main menu over the same scene, give it in [`onUpdate`](../net/using.md#what-replicates).

[Make it multiplayer](make-it-multiplayer.md) takes a whole game there.
