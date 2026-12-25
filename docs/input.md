# Input

A game should not care which key the player pressed, only what the player wants to do. This part turns keys and mouse buttons into named actions, such as Jump, and hands them to your code. Read this page when you add a control, or when a press goes missing.

## The ideas

- **An action** is a name for what the player wants: `"Jump"`, `"Fire"`, `"Move/Right"`. Your code asks for the name, and never for a key.
- **A binding** ties a key or mouse button to an action. An action may have several, which players may change.
- **An axis** is an action with a value from -1 to 1. Each binding has a scale, so D can push `"Move/Right"` to 1 and A to -1.
- **The frame's answer** is what the keyboard and mouse do now, for menus, the pointer and what is only seen.
- **The tick's command** (`InputCommand`) holds every action's value for one tick, and every press and release since the tick before. It is for what moves the world, and it is what a network game sends to the server.
- **Who holds a press** is settled when it begins. A click that starts on the game's menu belongs to the menu, not to the gun behind it.

A behavior asks with `pressed`, `held`, `released` and `axis`. In `onFixedUpdate`, and in what a behavior's `after` calls, these four read the tick's command, and anywhere else they read the frame.

## Listing actions

List each action under `actions` in `project.json`, with the controls that drive it. In the editor, the Input page of **File > Settings...** has the same list, and **Pushes Below Zero** in a key's menu is the scale -1.

```json
"actions": {
    "Fire":       ["Left mouse"],
    "Jump":       ["Space", "W"],
    "Move/Right": ["D", {"bind": "A", "scale": -1}]
}
```

`axis()` adds up the scales of the controls that are down and keeps the sum between -1 and 1, so two opposite keys cancel out. An action counts as down once that value reaches 0.5 either way.

Only the keyboard and the mouse can drive an action. Their names, such as `"Left Shift"`, `"F12"` or `"Mouse 4"`, are all in `key.h` (below). A key is named by its place: `"W"` is the key where a US keyboard has W. An unknown name is skipped with a warning. An action that your code reads and the list does not have is never pressed, and warns once.

## Rebinding

A [key button](ui/using.md#key-buttons) needs no code ([recipe](recipes/saves-and-settings.md#show-a-key-and-let-the-player-change-it)). `input().rebindOnNextPress("Jump")` gives the action the next key or mouse button pressed, and Escape gives up. An action that held that key takes the one Jump gives up. The runtime keeps the bindings the player changed (`controls.json`), so the rest follow the game's next version.

## On the frame

In `onUpdate` and `onRealtimeUpdate` the calls answer for this frame. The devices are read once a frame, before any system runs, and a tap shorter than a frame still counts. `input()` also gives the pointer in window pixels, how far it moved, and the wheel.

- **To look around with the mouse**, give the camera a [`FollowCamera`](render/using.md#cameras) and disable the cursor: `input().setCursorMode(Vkm::Platform::CursorMode::Disabled)`. The mouse's own movement then counts, without the desktop's speed and acceleration. The camera turns as the player chose, and stands still under a menu. A look of your own reads `pointerDelta()`, and `mouseSensitivity` and `invertY` of `playerSettings()`.
- **A device that something else is using reads as untouched.** In the editor, a panel may have the keyboard or the mouse. In every program, a click that begins over the game's own UI reaches only the action `UI/Click`.
- **Typed text** goes to the [text fields](ui/using.md#text-fields), and while one has the focus no key reaches an action.

## On the tick

In `onFixedUpdate` the calls read the command of this entity's tick:

```cpp
void Player::onFixedUpdate(float dt) {
    if (pressed("Jump")) jump();
}
```

**Never read the frame in a tick.** Ticks and frames do not line up. Between two ticks there may be several frames, and a tap there would be lost. A slow frame runs several ticks, and each would see the same press again. The command has neither fault, as it holds each press exactly once.

**To move where the camera looks**, turn the two axes by the view. Each command carries the camera's view as the player last saw it:

```cpp
body->moveInput = alongView(axis("Move/Right"), axis("Move/Forward")) * speed;
```

**To send state of your own with each command**, such as how far a bow is drawn, call `input().setPayload(bytes, size)` with up to `MAX_COMMAND_PAYLOAD` bytes. Every command carries them as they are, until you change them. What must arrive once, or names an entity, is a [message](net/using.md#messages) instead.

A command has room for `MAX_INPUT_ACTIONS` actions: the engine's `UI/Click`, then the game's in the order of their names. An action past that logs a warning and can be read on the frame only.

## What the engine binds

The engine has one action of its own, `UI/Click`, with which the UI presses its buttons. It is the left mouse button unless your game lists another control for it.

## What it talks to

- **[script](script.md)** reads the actions, through a behavior's calls.
- **[net](net.md)** sends each tick's command to the server, and runs old commands again to correct a client. It also checks that both ends [list the same actions](net/using.md#the-handshake).
- **[ui](ui.md)** says where the game's panels are, so that a click on one stays there.
- **[core](core.md)** reads the devices at the start of the frame, and makes one command for each tick.
- **[io](io.md)** reads the list from `project.json`, and **[modules](modules.md)** has vkmPlatform, which reads the devices.

## Go deeper

| To | Read |
|---|---|
| Move, jump or aim by an action | [Moving and acting](recipes/moving-and-acting.md) |
| Know how the window reads the keys and the mouse | vkmPlatform's `docs/how-it-works.md` |

## Where the code is

- `src/engine/input/` holds the values: `input_binding.h` has the bindings and their names, which are vkmPlatform's (`tests/io/project.cpp`), and `input_command.h` a tick's command.
- `src/engine/core/input_map.h` is the map from keys to actions, with every question you can ask it. It reads vkmPlatform's `InputState` once a frame (`InputMap::update`) and makes each tick's command (`InputMap::beginTick`). A test fills `InputState` itself (`InputState::setKey`).
- `modules/vkmPlatform/vkm_platform/input/key.h` lists every key and button by name.
