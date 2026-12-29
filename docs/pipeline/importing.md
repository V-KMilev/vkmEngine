# Importing art

This page is for bringing models, images and sounds into a project. It says which files the engine reads and how it names the assets inside a model. It also says how to change the way a file is read, and what ends up in the package that players get.

Keep the art under `assets/` in version control, and the small files beside it too. Everything in `cooked/` is made from them, so deleting it costs only another cook.

## Bringing a file in

Put the file anywhere under the project's `assets/`, or drop it on the editor's window. The editor copies a dropped file into `assets/textures/`, `assets/audio/` or `assets/fonts/`, and a model into a folder of its own under `assets/models/`, with the files that it names. It cooks them while you go on working. A model is also placed in the scene where you look, as one undo step, unless you opened another scene or pressed Play meanwhile. A toast then says so.

A file that you have changed does not replace the one in the project when you drop it again. It comes in beside it under a new name, such as `crate (2)`, and a toast says so. A model that is the same but whose picture has changed keeps the project's picture, and a toast says that too. To change what the level already shows, save the file over the one under `assets/`, and a model's pictures with it.

| Kind | Files |
|---|---|
| Model | `.gltf`, `.glb`, `.fbx`, `.obj` |
| Image | `.png`, `.jpg`, `.jpeg`, `.tga`, `.bmp`, and `.hdr` for light |
| Sound | `.wav`, `.mp3`, `.flac` |
| Font | `.ttf`, `.otf` |

An image's file does not say whether its numbers are a color, a normal or plain data. The place that uses the image says so ([How an image is read](../resource/using.md#how-an-image-is-read)). An image imported on its own is read as color.

## Importing a model

Every format is read into the engine's own space: right-handed, +Y up, in meters. A rig made in centimeters arrives in meters. Normals that a file lacks are made from its faces, and tangents from its texture coordinates (MikkTSpace).

The assets of a model are parts of its file, and each part has a [name](../io/using.md#names):

| Part | What it is |
|---|---|
| `<file>:mesh<i>` | A mesh. In glTF, every primitive of each mesh in turn. In FBX and OBJ, node by node, each split by material. |
| `<file>:mat<i>` | A material of the file. A mesh that has none gets one with the defaults. |
| `<file>:skeleton` | The rig: every joint that a mesh names, and the nodes that join them. A file with two separate rigs gets no rig: its meshes come without their bones, its clips are not made, and the log says why. |
| `<file>:clip<i>` | An animation. In FBX, only the takes that animate something. |
| `<file>:img<i>` | An image that the file carries inside it. An image that lies beside the file is named by its own path. |

The numbers follow the file's own order. So when you export the model again and keep that order, every name stays good. The parts that the export left as they were are not cooked again, so a small change to a large model is quick.

- **A vertex keeps its four strongest bones.**
- **Morph targets and the colors of vertices are not read.** The log names a model whose vertices have colors.
- **A material reads all its maps at one set of texture coordinates,** the model's first, and with one texture transform, that of its color map. The log names a material that asks for more.
- **How a model wants its images repeated or smoothed is not read.** An image that must stay sharp needs a file of its own, with [settings](#the-files-beside-the-art) beside it, because one inside the model has none. The log names each image that the model wants sharp.
- **A compressed or sparse glTF is refused,** and so is one that requires an extension the engine does not decode. The log names the reason.
- **An animation moves the bones of a rig.** One that moves the nodes of a model without a skin is not read. The model comes in without it, and the editor says that a part is missing.
- **A file with animations and no mesh** is bound to a rig of another file. When exactly one of the loaded rigs has any of the bones it moves, the import writes that rig into the file's settings. Otherwise name the rig there yourself. The import keeps a rig that is named.

**A folder of images becomes a material** with **From Folder...** among the materials of the Assets window, which lists every folder under `assets/`. The `.material` lies beside the folder, and those of a folder with several sets lie in it. One that is there already is opened as it is. The last of these words in an image's name says which map it is, in capitals or not:

| Map | Words |
|---|---|
| Albedo | `color`, `basecolor`, `base_color`, `albedo`, `diffuse`, `diff` |
| Normal | `normal`, `norm`, `nor` |
| Metallic | `metallic`, `metalness`, `metal` |
| Roughness | `roughness`, `rough` |
| Occlusion, roughness and metallic in one | `orm`, `arm`, `occlusionroughnessmetallic`, `occlusion_roughness_metallic` |
| Roughness and metallic in one, as in glTF | `metallicroughness`, `metallic_roughness` |
| Occlusion | `ao`, `occlusion`, `ambientocclusion`, `ambient_occlusion` |
| Emission | `emission`, `emissive`, `emit`, `glow` |

A word of two or three letters has to stand alone, as in `wall_ao.png`. What stands before the word is the name of the set. Two images for the same map whose sets have different names, such as `lamp_diff.png` and `lamp_glass_diff.png`, make the folder one of several sets: each becomes a material of its own (`lamp.material` and `lamp_glass.material`), and no map of one goes into the other. In any other folder all the images are one set, whatever stands before the words. An image with the name of a set alone, such as `metal01.png` beside `metal01_metalness.png`, is a picture of the whole and no map. Of two images of a set for one map, the word that stands first in the table is taken. The log names each image that was left out, and why: a displacement, for example, because no material reads one, or a normal map for DirectX (`dx`), because its green points the other way.

## The files beside the art

**`<file>.import`** holds a file's settings. It exists only when a setting is not its default, and it holds only the settings that differ:

| Of | Key | What it does |
|---|---|---|
| An image | `wrap` | What lies past the edge: `"clamp"`, `"mirror"` or `"border"`. By default the image repeats. |
| An image | `"filter": "nearest"` | Keeps the pixels sharp, for pixel art |
| An image | `"mips": false` | Makes no smaller copies of the image |
| An image | `"compress": false` | Keeps every texel as it is, for a logo or a line of text |
| A model | `lods` | Coarser levels for a mesh part, each as a share of its triangles: `{"mesh0": [0.5, 0.125]}` |
| A model | `clips` | For a clip part, its `rig` when the rig is in another file, and its `markers` ([animation](../animation/using.md#markers)) |

A key that no setting has is reported, and the default is used. The editor writes the file for **Coarser Copies** on the Mesh card and for a file of clips, and deletes it when every setting is back at its default. The other settings of an image and the markers of a clip you write by hand. A file that does not parse is left as it is, and the log says so: mend it by hand.

**`<name>.material`** is a material made in the editor. It holds the values by field and the maps by name, and [the list of them](../reference/materials.md) is all you need to write one by hand. A model's own materials are parts of the model. They are read from it, so they follow a new export, and the editor does not change them. **Edit a Copy** on the Mesh card makes a `.material` from one and gives it to the entity. **Copy to Edit** in the material's window makes one that no entity uses yet.

**`<name>.terrain`** is a terrain ([terrain](../terrain.md#the-asset)).

## Levels of detail

A far mesh does not need all its triangles. **Coarser Copies** on the **Mesh** card gives the mesh up to four coarser levels. Whatever draws the mesh uses them, a terrain's plants too. Under the row you see from which distance this entity draws each level, and how many triangles the level has.

You set no distances. A level is drawn from where its difference from the mesh is about a pixel, so a thing that is twice as big keeps its detail twice as far.

Each level is a part of the model too, such as `assets/crate.glb:mesh0:lod1`. The cook makes it from the `lods` of the model's `.import`, which list the share of the mesh's triangles that each level keeps. To keep more detail in a level, raise its share there. The card only makes that list longer or shorter. That is no step for **Undo**, which takes back what you did before it. So a level that you take away and give back has the usual share again, and not the one that you wrote.

A level may keep more triangles than you ask for, because the cook stops before the shape changes too much. One with hardly fewer triangles than the level before it is never drawn, which the card and the log say. A mesh with [lightmap coordinates](#lightmap-coordinates) has levels of its own, which can keep more triangles. A skinned mesh has no coarser levels.

The lists of meshes in the editor leave the levels out. A search for `:lod` finds them.

## Lightmap coordinates

Baked light is read with a second set of texture coordinates, which the cook makes. It makes them only for the meshes that baked light falls on: those with an opaque material that a scene or a prefab holds with **Movable** off, or that a terrain has as plants. Such a mesh may have any number of triangles.

They take longer than the rest of a cook, so nothing waits for them. The editor makes them while you work, and the status bar says how far it is. Until they are there, the mesh is lit live. `vkm run` and `vkm package` make what is still missing.

A mesh that only code makes fixed, and that no scene or prefab holds so, has no such coordinates. It is lit live. So is a fixed mesh in a game started before a cook has made its coordinates, which `vkm run` does first. A game names each such mesh once in the log.

## Cooking

[Pipeline](../pipeline.md#from-a-file-to-the-screen) says what the cook does and when it runs. These things follow from it:

- **The editor watches the files.** Once a second, while no game plays, it looks for files that changed on disk, cooks them and reads them again in place. So a texture that you export again shows almost at once. On Windows, a program that saves by renaming over the file is refused while the editor cooks it, so save again once it is done.
- **A save never writes over a material or a terrain that changed on disk.** When you changed it in the editor too, the save names its file, the scene stays unsaved, and the file is read again. **Undo** then brings your edits back, and the next save writes them. A file that does not read, such as one with the marks of a merge in it, is left alone. Mend it, and the editor reads it. Or delete it, and the next save writes yours.
- **The game and the server cook nothing.** They report an asset that is not cooked and leave it out. `vkm run` cooks before it plays.
- **The names of files and folders must be UTF-8.** Any other is left out and reported, so rename it. An old archive can leave such names on Linux.

**To move or rename a file, use the editor's Rename File,** in the menu of an asset's or a prefab's tile. It writes the new name into every file of the project that names the old one, as one undo step. Code under `src/` that spells the old path is not changed, but the editor says which. A file that `project.json` names is refused: change it in **File > Settings...** first. So is a picture that a model names, because the name is in the model's own file, and so is a model that would leave files beside it behind. **Delete File** is refused while anything names the file, and while a file that may name it does not read. When you move a file outside the editor, whatever named it keeps the old name and is reported.

A new engine release may change the form of cooked files. That costs you one cook, and never a change to your own files.

## A package

`vkm package` makes the folder that players get. Of your project it takes the gameplay module, [the shared libraries](../recipes/bring-a-library.md) that `CMakeLists.txt` names, and what the cook listed in `cooked/package.json`. The cook lists these, and nothing else:

- `project.json`, the scenes and the prefabs;
- the cooked file of every asset that a scene, a prefab or `project.json` names;
- the icon, which the window opens by its path.

Source art stays behind, and so do `.import`, `.material` and `.terrain` files. From the engine's own folder a package takes only what a game reads, such as the shaders, the font and the icon.

**An asset that only your code names does not ship.** The cook finds assets through the scenes and prefabs: the fields of their components and behaviors. So give a behavior an `AssetRef` field and set it in the editor, and do not spell the name in code.

## The engine's own files

The engine's folder has the same shape as a project's: files under `assets/`, and a cook of them. Each build tree of the engine keeps its cook in its own `cooked/` (`engineCooked` in its `engine.json`), so two trees never write to one folder. An SDK and a package keep it in their copy of the engine's folder. What only the engine and the editor read, such as the fonts and the sounds of the weather, lies in `assets/engine/`. `assets/README.md` says what each folder is for.

**A default that a scene names is the project's own copy.** The shapes of the **Create** menu (`assets/meshes/`) and the default material (`assets/materials/default.material`) are copied into the project, at the same path, the first time a scene uses one. So a project holds every file that its scenes name, and you may change the copy. A file that the project already has at that path is left alone.

The [ready-made effects](../editor/using.md#creating) of **Create** come in the same way. What they draw and play is copied to the same path under `assets/effects/`, and the prefab itself to `prefabs/effects/`.
