# When something goes wrong

This recipe helps you find out why your game does something that you did not mean. It begins with the quickest look, and ends with a game that crashes.

1. **Read the log.** Each program writes one into the project's `logs/`, such as `vkm_runtime.log`. In the editor the Console shows it as it grows, and its **Errors** view lists what your project caused. `LOG_INFO("speed %.1f", speed)` adds a line of your own. `LOG_WARNING` and `LOG_ERROR` do the same, and stand out.
2. **See it in the world.** `debugDraw().sphere(center, radius, color)` marks the place that your code worked out ([Debug drawing](../render/using.md#debug-drawing)). The editor's view draws what the engine works with, such as the colliders, the contacts and the bounds. To see one of them over the game as it plays, turn it on under **View > Show**.
3. **Stop the time.** In the editor, press **Pause** while the game plays, and then **Step** for one tick at a time. Select an entity, and the Inspector shows its values.
4. **Stop at a line of your code.** `vkm run -v` prints each command that it runs, after a `+`, and the last one starts the game. Start that one in a debugger:

```sh
gdb --args <the command>
```

`b Game::Spinner::onFixedUpdate` names the function to stop in. The debugger does not know it yet, because your code is loaded after the start, so answer `y`. Then `run` starts the game, `next` goes one line on, `print degreesPerSecond` shows a value, and `bt` shows who called. Your code is compiled to run fast, so the debugger passes over some lines, and some values read `<optimized out>`.

The compiler that `vkm` fetched brings `gdb`, and the `addr2line` below. Both are in one of the folders that `vkm toolchain --path` prints. Clang brings `lldb` and `llvm-addr2line` instead. They take the same words, but you start the game with `lldb -- <the command>`.

5. **Let your code editor help.** `vkm build` writes `build/development/compile_commands.json`, which says how each of your files is compiled. Point your code editor at that file, and it can complete the engine's names and mark a mistake as you type. An editor that uses Clang's tools also says that it does not know two of GCC's switches. That does no harm.

## When it does not build

Begin with the compiler's first error and the notes below it, because the later errors often follow from it. When it says `expected '}'` at the end of a file, and a note names the line of a `VKM_BEHAVIOR` or a `VKM_REFLECT_BEGIN`, that block has no `VKM_REFLECT_END()`.

## When it crashes

The program leaves a report beside its log, a text file whose name begins with `crash-`. It says what happened and which functions were running, the last one first. Each has an address and the file that it is in. The file of your code begins with `libgame`, or with `game` on Windows. On Linux this turns its address into a line of your code:

```sh
addr2line -f -C -e bin/libgame.so <address>
```

Do it before you build again, because the address belongs to the build that crashed. A report from Windows names the command that reads it, and `vkm toolchain clang` fetches that one. In a debugger the game stops by itself where it crashes.

A crash on a player's computer is read with the symbols of the package ([Ship a game](ship-a-game.md#when-it-crashes-on-a-players-computer)).
