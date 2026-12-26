# Inside resource

This page says how the manager stores assets, and how the rest of the engine learns that one has changed. Read it before you write a cache that follows assets, or change how assets are kept or freed.

How a game uses the manager is in [Assets in a game](using.md). How an asset comes from its file is in [Inside io](../io/inside.md#loading-an-asset).

## Versions and revisions

A version belongs to one asset, and a copy of that asset compares it. `commit(handle)` moves the asset's `version()`. `GLAssetMirror` keeps the version it last uploaded, and uploads again only where the two differ.

`commit(handle, regions)` also says where in the asset's grid the change lies: which texels of a texture, or which vertices of a terrain. A list of regions is one change. `Resource::changedSince(version)` then gives a reader that holds an older version the regions changed since, kept apart. So two dabs of a brush in one frame are read where each one lies, and not over all that lies between them. It gives no answer, and the reader reads everything again, in three cases: a commit since then named no region, the contents were swapped or replaced, or more commits lie between than the ticks of the longest frame can make (`Resource::KEPT_CHANGES`).

A revision belongs to the manager, and a cache over many assets compares one of these numbers:

| What is cached | Compares | What moves it |
|---|---|---|
| A list of assets, what each one holds, what names what | `revision<Kinds...>()` for the kinds it reads, or `revision()` for all | Anything that a walk over them could see: an add, a commit, a swap, a replacement, a rename, a removal, another graph |
| Values worked out from assets that exist already, such as a fixed mesh's box in the world | `revisionWithoutAdds<Kind>()` | The same, but for an add |
| Handles and versions kept from frame to frame | `epoch()`, and each handle whole | Another graph, and another asset in the slot |

**`revision` is the one to use.** It never repeats a number, whichever graph comes or goes, so a cache needs to compare nothing else. `revisionWithoutAdds` is for `VisibilitySystem`, which would otherwise work out its columns again at every asset that an arriving model adds.

The **graph** is all the assets the manager holds. The editor empties it when it opens another project. The new graph starts again at the same indices, generations and versions, so the backend drops every copy when the epoch moves. A scene's load does not move the epoch, in a game or in the editor: the next world comes into the same graph, and what both worlds use is kept ([Loading a scene](../io/inside.md#loading-a-scene)). What the old world alone used goes, and the next asset takes its slot, under another generation and at the first version again. So a cache with something for each slot compares the generation too, and drops what is of another asset (`GLAssetMirror`, `PreviewCache::evictOther`).

**An asset that still holds what its file gave is marked as read** (`markRead`, `Resource::isAsRead`). A world's load takes such an asset as it is, and reads any other again as the new world takes its place. So a world starts from its files, whatever a game or an unsaved edit changed, and a load that fails leaves those changes. When a file does not read, the empty asset that stands in for it is marked as read too. When an asset is read again and its file no longer reads, the asset keeps what it held and is not marked.

## Storage

- **The manager has a slot for each of the engine's kinds and for no other type.** Storing a type that a gameplay module declares does not compile, because the slot would keep using the module's code after a script reload unloads it.
- **A skeleton and a clip are checked as they come in** (`add`, `swapValue`) and are never edited in place, so the code that poses them trusts every one that the manager holds.
- **A texture is filed by its name and its use** (`findTexture(name, use)`), as one image read in two ways is two textures.
- **Each manager has its own queue for what the workers read** (`loads()`). So two engines in one process, such as a test's server and client, each land their own reads, and a read for a manager that is gone is dropped. `swap` hands the queue over with the assets.
- **The runtime frees a texture's texels** once the backend has uploaded them, when they are what its file gave (`RenderSystem::setFreesPixels`). The editor keeps them, and a server never reads them (`AsyncLoadQueue::setUnseen`). [The kinds](using.md#the-kinds) says what this means for a game.

## Key files

[Resource](../resource.md#where-the-code-is) names the folders and the headers to start with. Beside them:

- `src/engine/resource/resource.h` - `Resource`, its version and its changed regions
- `src/engine/resource/async_load_queue.h` - what the workers have read, on its way to the frame
- `src/engine/resource/collision_meshes.h` - the collision shapes made from meshes and terrains
- `src/engine/resource/asset/texture_params.h` - how a texture is stored and sampled
