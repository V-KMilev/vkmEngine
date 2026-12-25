# Events

An event is a message that some code sends and other code hears, without either knowing the other. Any struct can be an event, and whoever asked for its type hears it. Read this page before you send or hear one, in a game or in the engine.

## Using it

```cpp
struct DamageEvent { EntityId target; int amount; };

subscribe([this](const DamageEvent& e) { takeDamage(e.amount); });   // in a behavior's onStart

events().emit(DamageEvent{target, 50});      // every listener runs now
events().enqueue(DamageEvent{target, 25});   // at the next flush
```

The type is the channel: a listener for `DamageEvent` hears only those.

- **`emit` runs every listener at once**, before it returns. Use it when the reaction belongs in the same tick.
- **`enqueue` puts the event in a queue.** Use it for anything that can wait. The queue is emptied (a flush) at the beginning of every tick's simulation, and once more in each frame. So how soon a reaction comes does not depend on the frame rate.

A flush delivers events in the order they were queued, whatever their types. So every computer of a network session runs the listeners of a tick in the same order. An event that is queued during a flush waits for the next one.

**In a behavior**, `events()` is an `EventSender` (`src/engine/base/event/event_bus.h`), which can only send. To hear an event, use the behavior's own `subscribe`, whose listener goes when the behavior goes. A listener that outlived a reload of the gameplay module would call code that is no longer loaded.

**In a system**, `ctx.events` is the whole `EventBus`.

## Promises

- **The bus is for the main thread only.** Nothing in it locks, and a build with asserts stops at a call on a thread of the pool.
- **A listener may subscribe and unsubscribe while it runs**, and may remove itself. One that was added during a delivery hears nothing of that delivery.
- **A `flush()` called by a listener does nothing.** The flush that is running goes on and delivers the rest.
- **A system's listener that throws ends the delivery.** The exception reaches whoever called `EventBus::emit` or `EventBus::flush`. After an `emit`, the listeners after it have not heard the event. After a flush, every event that was not yet delivered is lost. The bus itself still works. A behavior's listener ends nothing: its error is reported, and the delivery goes on.
- **In a network game a tick can send its events again.** A client that guessed wrong runs its last ticks once more. So ask `isReplaying()` before an event that must be heard once ([The five questions](../net/using.md#the-five-questions)).

## How the bus keeps them

Each event type has a bus of its own (`Bus`), made by its first subscribe or enqueue and kept in a `TypeRegistry`. `EventBus` remembers which of them each queued event is on, in the order of the queue. A bus holds code of the event's type. So before a script reload unloads the old module, `EventBus::dropIdleBuses` drops every bus that has no listener, with what is queued on it ([Unloading a module](../script/inside.md#unloading-a-module)).
