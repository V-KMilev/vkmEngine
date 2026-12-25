# Resource

A game's art and sound are its assets. This part keeps every asset that is loaded, gives it a name, and lets all that use it share one copy. Read this page before your code loads, makes or changes an asset.

## The ideas

- **An asset** is one piece of loaded content. There are eight kinds: mesh, texture, material, skeleton, animation clip, sound, terrain and font.
- **The manager**, `ResourceManager`, owns every asset. A behavior reaches it with `resources()`. Nothing else keeps an asset alive or frees one.
- **A handle** says which asset you mean. It is small and cheap to copy. When the asset is gone, the handle can tell you so.
- **A name** is what a file calls an asset by: the path of the asset's own file, such as `assets/rock.png`. One name is one asset, so a hundred crates share one mesh. A handle means nothing after the program ends, so files store names.
- **A reference**, `AssetRef`, is how a component, a behavior or another asset holds an asset, as a material holds its maps. It is a handle that also remembers the name when the asset could not be found, so that a save loses nothing.
- **A version** counts an asset's changes. After your code changes an asset it commits the change, and the version moves. The renderer compares versions, and sends the asset to the graphics card again only when it must.
- **How an image is read** depends on where it is used. One image can be a color in one place and plain numbers in another, and it is then two textures.

## How an asset arrives

A scene names its assets. When the scene loads, the engine asks for each one by name. An asset that is already loaded is used as it is.

Large assets do not stop the frame. A mesh or a texture exists at once, but empty, and a worker thread reads its file. Once a frame the engine takes what the workers have read and puts it in place, before the frame is drawn. The other kinds are read whole, at the moment they are asked for. The loading screen covers a new scene until it is ready to show.

When the game moves to another scene, the assets that both scenes use stay loaded. The rest are freed.

What is loaded is not the art file itself. The [pipeline](pipeline.md) has already turned the art into a form that loads fast.

## What it talks to

- **[io](io.md)** finds the file behind a name, reads it, and gives the asset to the manager.
- **[pipeline](pipeline.md)** turns art files into the files that io reads.
- **[render](render.md)** keeps on the graphics card a copy of each asset that it draws, and follows the versions.
- **[ecs](ecs.md)** holds the components, whose fields refer to assets.
- **[script](script.md)** lets your code find, make and change assets.
- **[physics](physics.md)**, **[animation](animation.md)**, **[audio](audio.md)**, **[ui](ui.md)** and **[terrain](terrain.md)** each read the kinds they need.

## Go deeper

| To | Read |
|---|---|
| Find, make or change an asset in a game, and learn what each kind holds | [Assets in a game](resource/using.md) |
| Bring art into a project | [Importing art](pipeline/importing.md) |
| Change how the manager stores assets, or make a cache that follows them | [Inside resource](resource/inside.md) |
| Know what a load does, step by step | [Inside io](io/inside.md#loading-an-asset) |
| Add a kind of asset to the engine | [The recipe](recipes/add-an-asset-kind.md) |

## Where the code is

- `src/engine/resource/` holds the manager: `resource_manager.h`, `handle.h`, `asset_ref.h`, and the list of kinds in `asset_type.h`. The folder `asset` in it has a header for each kind.
- `src/engine/system/async_loader/` holds the system that takes what the workers have read and puts it in place, once a frame.
