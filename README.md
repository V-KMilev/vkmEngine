<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/engine/logo/vkm_engine_logo_mono.png">
  <img src="tools/logo/vkm_engine_logo.png" alt="vkmEngine" width="300">
</picture>

<h3>Build games, not engines.</h3>

<p>A C++ game engine with everything between an idea and a shipped game already in it:<br>
an editor you press Play in, gameplay that reloads like a script and runs like native code,<br> multiplayer from the first line, and one command to ship.</p>

<p>
  <a href="https://vkmengine.com"><b>Website</b></a> &nbsp;&bull;&nbsp;
  <a href="https://vkmengine.com/docs/"><b>Docs</b></a> &nbsp;&bull;&nbsp;
  <a href="docs/getting-started.md"><b>Getting started</b></a> &nbsp;&bull;&nbsp;
  <a href="CHANGELOG.md"><b>Changelog</b></a>
</p>

<p>
  <img src="https://img.shields.io/github/v/tag/V-KMilev/vkmEngine?style=for-the-badge&label=version&color=ff6b2c" alt="Version">
  <img src="https://img.shields.io/badge/C%2B%2B17-15191f?style=for-the-badge&logo=cplusplus&logoColor=ffb070" alt="C++17">
  <img src="https://img.shields.io/badge/OpenGL%204.5-15191f?style=for-the-badge&logo=opengl&logoColor=ffb070" alt="OpenGL 4.5">
  <img src="https://img.shields.io/badge/Windows%20%7C%20Linux-15191f?style=for-the-badge" alt="Windows and Linux">
  <a href="LICENSE"><img src="https://img.shields.io/badge/no%20royalty-2a9d8f?style=for-the-badge" alt="No royalty: the vkmEngine License"></a>
</p>

<img src="docs/pictures/editor.jpg" alt="The editor with Paintball's yard open: a plywood deck selected with its move handles, the Hierarchy at the left, the deck's components in the Inspector at the right, the project's materials in the Assets window below" width="100%">

</div>

## Why vkmEngine

<table>
<tr>
<td width="50%" valign="top">

**Gameplay in C++, hot-reloaded**<br> A game is its own project, and its code is its own module: change it and the editor reloads it without closing.

</td>
<td width="50%" valign="top">

**Play inside the editor**<br> Press Play to run the game in the viewport; Stop puts the scene back exactly as it was. Scene, material, terrain and settings edits are undoable.

</td>
</tr>
<tr>
<td valign="top">

**Multiplayer built in**<br> Server-authoritative simulation with client prediction and rollback, on physics that replays to the bit, and a dedicated server for any project that sets up its networking.

</td>
<td valign="top">

**Ship in one command**<br> `vkm package` builds, cooks and hands you the game a player gets. Windows and Linux; OpenGL today, Vulkan on the roadmap.

</td>
</tr>
</table>

## What a game looks like

A game is a project; its gameplay is behaviors, C++ classes the editor reloads each time you build them. A field in the reflect block is saved with the scene and tuned in the inspector:

```cpp
// src/crate.h
#pragma once

#include "system/script/behavior_api.h"

namespace Game {

namespace Engine = Vkm::Engine;

class Crate : public Engine::Behavior<Crate> {
    public:
        void onFixedUpdate(float dt) override;
        void onCollisionEnter(const Engine::Collision& hit) override;

    public:
        float pushStrength = 6.0f;

        Engine::AssetRef<Engine::AudioClipAsset> thud;
};

} // namespace Game

VKM_BEHAVIOR(::Game::Crate)
    VKM_F(pushStrength)
    VKM_F(thud)
VKM_REFLECT_END()
```

Its hooks hold what it does:

```cpp
// src/crate.cpp
#include "crate.h"

#include "base/math/axes.h"
#include "ecs/component/physics/rigidbody.h"

using namespace Vkm::Engine;

void Game::Crate::onFixedUpdate(float) {
    Rigidbody* body = tryGet<Rigidbody>();
    if (body && isSimulated() && pressed("Push")) body->linearVelocity += Math::WORLD_FORWARD * pushStrength;
}

void Game::Crate::onCollisionEnter(const Collision& hit) {
    playSoundAt(thud, hit.point);
}
```

[Scripting](docs/script/using.md) goes on from there: input, sounds, other behaviors, and what runs on the server.

## What's inside

Every feature, area by area: [Features](docs/features.md). Under the engine are libraries of its own, each a repository under `modules/` that also works alone: vkmLog, vkmPlatform, vkmAudio, vkmNetwork, vkmPhysics and vkmOpenGL, with vkmTest for their tests ([modules](docs/modules.md#the-engines-own-libraries)).

<table>
<tr>
<td width="33%" valign="top">

**Rendering**<br>
<sub>Forward+ clustered lighting, cascaded, spot and cube shadows, lightmaps for fixed lights, a procedural sky, weather with clouds, volumetric fog, rain, snow and storms, an irradiance volume and reflection probes, screen-space reflections, GTAO, a spectral sea, lakes and rivers, terrain, decals, particles, bloom, color grading, and a render scale enlarged along edges and sharpened.</sub>
</td>
<td width="33%" valign="top">

**Physics**<br>
<sub>Fixed-step rigid bodies over box, capsule, mesh and terrain colliders, a sequential-impulse solver that replays to the bit, joints, buoyancy, collision layers, raycasts and sleeping.</sub>
</td>
<td width="33%" valign="top">

**Characters**<br>
<sub>Skeletal import, GPU skinning, clip blending, bone sockets, ragdolls and a character controller that takes steps and slides along walls.</sub>
</td>
</tr>
<tr>
<td valign="top">

**The editor**<br>
<sub>Play mode, undo/redo of scene, material, terrain and settings edits, prefabs with per-instance overrides, a terrain sculptor, assets in windows of their own, render settings live, and a cooker.</sub>
</td>
<td valign="top">

**Multiplayer**<br>
<sub>Client-server over UDP with snapshot interpolation, lag compensation and snapshots that carry only what a connection has not confirmed.</sub>
</td>
<td valign="top">

**Core**<br>
<sub>An open ECS over sparse sets, generational handles, a staged system pipeline, compile-time reflection, a fork-join thread pool, a typed event bus, spatial audio, an in-game UI with SDF text, and a loading screen that shows the game is working.</sub>
</td>
</tr>
</table>

<table>
<tr>
<td width="50%" valign="top">
<img src="docs/pictures/square.jpg" alt="Light the Town's square at dusk: the lamplighter lowers the pole from a lamp that has just caught, sparks round it and the flame's arc still in the air" width="100%">

**Light the Town**<br>
<sub>One player, third person, two levels: light a town's lamps at dusk, then the harbor's at night, before the clock beats your best. `examples/light_the_town/`</sub>
</td>
<td width="50%" valign="top">
<img src="docs/pictures/yard.jpg" alt="A match in Paintball's yard: a rival in red, splashed with the player's yellow paint, on the steps of a dugout, with brick walls and plywood bunkers behind" width="100%">

**Paintball**<br>
<sub>Two to four players online, first person, each painting in their own color. Ten hits put a player out, and whoever lands the last one gets the point. `examples/paintball/`</sub>
</td>
</tr>
</table>

## Install

```bash
# Linux
curl -fsSL https://github.com/V-KMilev/vkmEngine/releases/latest/download/install.sh | sh
```

```powershell
# Windows, in PowerShell
irm https://github.com/V-KMilev/vkmEngine/releases/latest/download/install.ps1 | iex
```

You need no administrator and no compiler. On Linux you need a system no older than Ubuntu 22.04, Debian 12 or Fedora 36, and the C library's headers ([what you need](docs/getting-started.md#what-you-need)). The installer checks the download against the release's `SHA256SUMS` before it unpacks anything, and your first build fetches the compiler that the engine was built with. Then open **vkmEngine** from your app menu, or:

```bash
vkm new mygame                   # or: vkm new town -t light_the_town, a copy of an example
cd mygame
vkm run                          # build, cook and play
vkm package                      # the game a player gets
```

[Getting started](docs/getting-started.md) goes on from there, and says how to choose Clang or another release. The [releases page](https://github.com/V-KMilev/vkmEngine/releases) also has the engine as a plain archive, and the examples as games that are ready to play.

## Building from source

To change the engine itself, install [what a build needs](docs/tools/building.md#what-you-need) first, [Git LFS](https://git-lfs.com) among it. Then:

```bash
git clone --recursive https://github.com/V-KMilev/vkmEngine
cd vkmEngine
cmake -B build -G Ninja
cmake --build build
./tools/vkm run examples/light_the_town         # build its module, cook, and play
./build/bin/vkm_editor examples/light_the_town  # or open it in the editor
```

The build makes [four programs](docs/app.md#the-four-programs): the editor, the runtime that plays a game, the server that hosts one, and the cook that prepares its art. [Building](docs/tools/building.md) says the rest: the targets, other compilers, and how to make an SDK.

## Documentation

The manual begins with [the engine on one screen](docs/README.md), and leads from there to every part. The [recipes](docs/recipes.md) each do one thing, such as light a scene or add a component. All of it is also online at [vkmengine.com/docs](https://vkmengine.com/docs/), with the API reference beside it.

## Contributing

Fixes and features are welcome: [CONTRIBUTING.md](CONTRIBUTING.md) says how to build, test and send one, and what the license asks of a contribution.

## License

vkmEngine is source-available under the [vkmEngine License](LICENSE). Make games with it and sell them, free, with no royalty; change the engine for your own games, which ship it compiled. Changes to the engine itself are shared only as contributions to this repository or in a fork of it on GitHub - the engine's source, changed or not, is not published or sold anywhere else, and it is not offered as an engine or toolkit of your own. [Each of the engine's own libraries](docs/modules.md#the-engines-own-libraries) has the same license, also when it is used alone. The third-party libraries under `modules/` keep their own, and so does the upscale in `shaders/opengl/post/upscale`, which is under MIT. `vkm package` puts all of them, and the engine's notice, in every game it builds.
