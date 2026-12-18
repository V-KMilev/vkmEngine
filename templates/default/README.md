# A vkmEngine project

    vkm run                build, cook and play it
    vkm run --players 2    the same with a local server, to test multiplayer
    vkm edit               build it and open it in the editor
    vkm serve              build, cook and host it for other machines (no window)
    vkm package            build, cook and assemble the game a player gets
    vkm doctor             when something will not build or start

`vkm -h` lists every command, and `vkm <command> -h` explains one.

`serve` and `run --players` need a vkmSetupNetwork entry in src/module.cpp, which says what a joining player is given. Without one they refuse to start rather than serving a game nobody can be in.

## What is here

    project.json    what the game is called, the engine it was made for, and
                    which scene it opens
    CMakeLists.txt  finds the engine and compiles every .cpp under src/ into
                    one module - a new file needs no edit here
    src/            your gameplay code
    assets/         your art, and the materials and shapes made in the editor;
                    a file's settings that are not the default beside it, in
                    <file>.import
    scenes/         your saved scenes
    .gitattributes  keeps your art in Git LFS, if you use it
    .gitignore      what the tools generate: build/ bin/ cooked/ logs/ dist/

`scenes/main.json` is the world the game starts in, named by `entryScene` in `project.json`; it names each asset by its file's path, `assets/meshes/cube.glb:mesh0` for one of the meshes a file holds. Save it from the editor and `vkm run` plays what you saved.

`src/module.cpp` holds the entry points a host looks for, and `system/script/module/module_entry.h` in the engine says what each is for. `VKM_GAME_MODULE()` writes the two every module has; each behavior registers itself through its `VKM_BEHAVIOR` block.

## One thing that will catch you

Forward is `-Z`, screen-right is `+X`, and up is `+Y` - glm's own convention, which is what `glm::quatLookAt` and every `Math::` helper already assume. Get it backwards and nothing errors; it just looks wrong, and the tell is controls that are mirrored rather than merely rotated.

Take the direction from `Math::computeForward` rather than writing a sign yourself.
