# Add an asset kind

An asset is something that is loaded once and shared, such as a mesh, a texture or a sound. A kind says what it is and how its file becomes what the game reads. Follow this recipe when none of the kinds fits: for a path that enemies walk, say, or a table of words. Data that belongs to one entity is a [component](add-a-component.md) instead.

A kind has two files. People change the **source**, such as a `.wav`. The **cooked** file is made from it, and the game reads only that. Sound is the simplest kind to copy, so look at each place where the code says `AudioClip`.

**1. Write the asset.** A struct that derives from `Resource`, in `src/engine/resource/asset/`, with its handle beside it:

<!-- snippet: ../../src/engine/resource/asset/audio_clip_asset.h -->
```cpp
struct AudioClipAsset : public Resource, public Audio::Clip {};

using AudioClipHandle = Handle<AudioClipAsset>;
```

It is plain data. When it can be broken, write a check that finds the first fault, as `findFontFault` does.

**2. Add the row.** `VKM_ASSET_KINDS` in `src/engine/resource/asset_type.h` lists the kinds. A row has the tag, the struct, the name, and a number for the cooked file. The last two are part of the file formats, so take a number that no kind has had. Then give the kind its place in `ASSET_DEPENDENCY_ORDER`, after every kind that it refers to. From here on the build tells you what is missing.

**3. Read and write the cooked file.** In `src/engine/io/asset/cooked/asset_cook.h` and its `.cpp`, a pair like `writeAudioClip` and `readAudioClip`. The reader checks every count against the length of the file before it makes room for it, because a file can be damaged. When the layout changes later, raise `COOKER_VERSION`, and everything is cooked again.

**4. Load it.** One line in `src/engine/io/asset/asset_loader.cpp` joins the kind to its reader, as here for a font:

<!-- snippet: ../../src/engine/io/asset/asset_loader.cpp -->
```cpp
template<> struct CookedKind<FontAsset>          : PlainKind<FontAsset, &AssetCook::readFont> {};
```

A kind that refers to other assets says how to load them, as `MaterialAsset` does below it. A large one can be read on the thread pool, as a mesh is. A server can read less of it: of a sound it reads the length alone.

**5. Cook it.** Reading source art is the [pipeline](../pipeline.md)'s work, and no game has that code:

- `kindOf` in `src/engine/io/asset/asset_names.cpp` says which file extension is this kind.
- The importer goes to `src/pipeline/import/`.
- A function in `src/pipeline/cook/cook.cpp` reads the source and writes the cooked file, and its row in `SINGLE_ASSET_KINDS` names it:

<!-- snippet: ../../src/pipeline/cook/cook.cpp -->
```cpp
    return decodeSound(source, clip) && put(cook, path, clip, &AssetCook::writeAudioClip);
```

**6. Show it in the editor, and check.** Three things are left:

- **The editor has a few places that ask for each kind,** such as its icon, its picture and its place in the browser. The compiler points at each one that has no answer for yours (`src/editor/asset_labels.cpp`, `src/editor/panels/asset_browser/asset_kinds.h`).
- **Write tests** of a round trip and of a damaged file ([Add a test](add-a-test.md)). `tests/io/` and `tests/pipeline/` have those of the other kinds.
- **Add the kind to the page** of what can be brought in ([Importing art](../pipeline/importing.md)).
