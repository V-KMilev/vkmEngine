# Cards and previews in the editor

How the editor shows things: the card of a component, the window of an asset, the small picture of each, and the marks over the scene. Read it before you add a card, a picture or a handle. To add a component with its card, follow [the recipe](../recipes/add-a-component.md).

## Inspector cards

The card of a component is two functions: its `cardInfo` (`panels/inspector/card_info.h`), which gives its title, its place in Add Component, its tip and its icon, and its `drawCard` (`cards.h`), which draws its rows. This is the whole card of a reflection probe:

<!-- snippet: ../../src/editor/panels/inspector/cards_light.cpp -->
```cpp
CardInfo cardInfo(Tag<ReflectionProbe>) {
    return {"Reflection Probe", AddSection::Light, "What shiny things nearby reflect", EditorIcon::Probe};
}

void drawCard(Rows<ReflectionProbe>& c, CardContext& card) {
    c.row<&ReflectionProbe::halfExtents>("%.1f m");
    c.row<&ReflectionProbe::falloff>();
    noteMovable(card, c.value().halfExtents);
}
```

The last line says how many meshes in the box the probe leaves out, as they may move. A row names a member of the component. Its label is the field's name in words, and its range and tip come from the field's `VKM_F` ([fields](../script/using.md#fields)), so a row holds no number of its own. The type of the member picks the widget (`ui/value_widgets.h`), as it does for the fields of a behavior. Rows that are rarely set fold under **More** (`Rows::more`), and a long card has sections (`Rows::section`). A list draws the rows of each of its elements (`Rows::each`), and takes out the one whose cross was pressed.

The build and the tests catch what is missing. Every component that a scene file stores needs the two functions and a `VKM_COMPONENT_CARD` row in the same file, so one without a card does not link. The row compiles the rest of the card there, from `component_cards.h`. The docs suite fails on a reflected field that no card names. A component with no field to show (`NetLocal`) is a small label under the entity's name. The card of a behavior is drawn by `drawBehaviorCards`.

When several entities are selected, an edit of a row reaches each that has the component (`Rows::shared`), and gives it only the part that was edited, such as one number of a vector (`FieldParts`). The two ends of a range go together, because one alone could pass the other there. A widget of the card's own returns the edited parts (`EditedParts`), or a `bool` for the whole value. An edited angle is no such part, as the others would lose their own rotation: they take the turn (`SharedParts`). Add reaches each entity that lacks the component, and Remove takes it from all. A list, or a field that names an entity, changes only in the active one, and so does what the card of a behavior or of a `Ragdoll` holds. A value that differs among them shows a dash until it is edited (`MixedParts`). The values are compared as the selection changes, and again after each step of the history, so in play the dashes stay those of the moment when you selected.

- **A control over the state of the session pushes no edit.** Playing and scrubbing an Animator, listening to a sound and previewing an effect change nothing that is saved.
- **Reset and Paste Values take only the authored fields** (`withAuthored`), and leave what the engine works out while it runs.
- **A card says so when its component will do nothing** (`cardNote`): a `Collider` with no `Rigidbody`, a UI element with no canvas above it. The check lives with the card. Add one wherever a component can do nothing without a word.

## Asset editors

A mesh, a texture, a material or a clip opens as a tab of the one asset window (`AssetEditors`). Each of these kinds has an `AssetEditor`, which knows its asset by handle. A terrain is edited in the Terrain window, and the other kinds have no editor. A tab closes when its asset is deleted, and all of them close with their project.

A mesh, a material or a clip turns in a `PreviewViewport`, in the studio of the [previews](#previews) or under the scene's sky. It is drawn again only when the view, the asset or that light changes. A texture shows as it is. What is done to an asset as a whole, such as renaming it or finding its users, belongs to the Assets window.

## Previews

One function makes the picture of every tile (`assetPicture`, `preview/asset_pictures.h`). A material, a mesh, a clip, a skeleton or a terrain stands on a stage (`EditorRenderHooks::renderPreview`). The stage is a studio of the editor's own (`assets/engine/editor/studio.hdr`) and not the scene's light. Through glass you see that studio, and the parts of the model behind the glass. All pictures are framed alike (`PreviewFraming`), and only the tonemap is the scene's. A mesh, and the character that a clip moves, shows in its model's own material, or in the engine's clay (`assets/engine/editor/clay.material`) where it has none that loads.

A prefab stands as it does in a scene before Play, a rig in the first pose of its clip (`poseAtRest`, [Inside animation](../animation/inside.md#key-files)). It is posed again when that clip or its skeleton is imported again. A prefab with a rig is turned around, because a character faces -Z in a scene and the stage is seen from +Z. The prefab is built for its picture in a scene of its own (`refreshFigure`). What it names and is not cooked goes to the editor's cook first, so its tile waits for that and no frame does.

A picture is made once, when its tile first shows. It stays on the GPU under a stamp of what it was made from (`PreviewCache`). Making one is [work ahead of need](../core/work-ahead-of-need.md): a frame makes as many as its share holds, and a tile that has to wait shows its icon. It is also kept on disk in the project's cooked folder (`cooked/pictures/`, `preview/kept_pictures.h`), with a list of the keys of the cooked files it was drawn from (`Resource::cooked`). A tile asks the disk first and is drawn only when no picture there fits. So the next session shows it at once, and an asset that changed is drawn again. A mesh that is not loaded still shows the picture kept of it. A picture that cannot be written is an error in the log, and is drawn again in the next session. The pictures of assets that are gone are deleted when a scene is opened (`KeptPictures::removeUnread`). The picture of a terrain is never kept on disk, and neither is anything made during play or while a gesture is open. A terrain's is made from its whole ground, so its tile stays as it was while a brush stroke is held.

A picture can need an asset that the scene does not use, such as a mesh's own material. That material is loaded only once the disk has no picture that fits, and the tile is drawn when its maps are read. So only the session that draws a picture pays for it in memory, and only for the tiles that come into view. What was loaded for a picture stays until another scene opens, or until Stop if it was loaded during play.

## Markers and picking

A marker is what a click picks where there is no mesh. A light, a camera, a probe, a decal, an emitter, a sound and a joint get one, drawn through ImGui (`EntityMarkers::markEntity`). A click goes to an element of the game's UI first. Else a click on a marker's disc picks it, unless a triangle under the pointer is nearer. Any other click picks by triangle (`mesh_pick.h`), and a mesh with bones by its box, because its triangles are stored in the bind pose.

The shapes in the world, such as colliders, the boxes of decals, camera cones, bones and the boxes of the selection, belong to `DebugDraw` ([Debug drawing](../render/using.md#debug-drawing)), and `DebugViewSystem` draws them from the scene. A collider made of a mesh is drawn by the edges where its surface ends or turns sharply (`MeshEdges`), because all its triangles would be too many to read. A line that the editor gives `DebugDraw` shows one frame late.

Each kind of **View > Show** is a category of `DebugDraw` (`SHOWN_KINDS`, `overlays/gizmo/shown_kinds.h`). The project's file for this person lists the kinds that are off in the editor's view, and the kinds that are on while the game has the view (`GizmoVisibility`). So a new kind shows from the start, and never over the game. In the editor's view, what is selected shows its marker and its shapes though their kind is off: the shapes are then lines of the category `Selection`.

## Shader hot reload

Shaders are not assets. They are read from the engine's `shaders/` and never cooked. The editor looks at them every so often, as a job of the cook, so that no frame waits for the disk. It then builds again the programs that read a file that was written (`ReloadWatcher`). The runtime never does. Art that changes on disk is the cook's to follow ([Cooking](../pipeline/importing.md#cooking)).

## Key files

- `src/editor/panels/inspector/card_info.h`, `cards.h` - the cards
- `src/editor/asset_editors/` - the asset window and its editors
- `src/editor/preview/asset_pictures.h` - `assetPicture`
- `src/editor/overlays/gizmo/` - the markers and the gizmo
