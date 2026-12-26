# Ship a game

This recipe turns your project into a folder that a player can download and run, without the engine, a compiler or your source files. It also says what to keep, so that you can read the report of a player's crash.

1. **Name it.** In **File > Settings...**, set the name, the version and the icon, a PNG of at most 256 pixels a side. On Windows the program file gets all three. The name may hold any character: the files and folders named after the game leave out what a file's name cannot hold, such as `:` and `?`. Keep the name once players have the game: their saves and settings are in a folder of that name, so a new one begins without them.
2. **Set the scene it starts with,** which is `entryScene` in `project.json`.
3. **Pack it:**

```sh
vkm package
```

The game is now in `dist/`, in a folder such as `mygame-0.1.0-linux-x64`, for the system you built it on. On Linux it may not start on an older system than yours, because it uses the C library that it finds there. It holds the program `bin/mygame`, your scenes, the cooked art that they use, and the license of each part of the engine. A [library that your code brings](bring-a-library.md) is beside the program.

4. **Run that game,** and play it once from start to end. It can differ from the one you know in three ways:
    - **It has no art that only your code names.** The log says which asset is missing. Name it in a field of a behavior, and set the field in the editor ([A package](../pipeline/importing.md#a-package)).
    - **It runs the shipping engine,** without asserts or debug drawing. `--development` packs it with both.
    - **It fills the screen** until the player chooses otherwise.
5. **Check its speed** on the slowest computer that you promise ([Measuring a change](../tools/testing.md#measuring-a-change)).
6. **Keep the symbols.** They are beside the game, in a folder that ends in `-symbols`. Keep them for each version that you give out, and do not give them out.
7. **Send the whole folder,** or the `.zip` or `.tar.gz` that `vkm package --archive` makes of it.

**A game for several players** needs a server. `vkm package` adds one, `bin/mygame-server`, to every game with a `vkmSetupNetwork` ([what a player is](../net/using.md#what-a-player-is)), and its menu starts it with `net().host()` ([hosting from the game](../net/using.md#hosting-from-the-game)). Only copies of one version play together, so raise it for each build you give out ([the handshake](../net/using.md#the-handshake)).

## Where the player's files are

The game writes nothing into its own folder. Its settings, its saves and its logs are in the player's:

| | Linux | Windows |
|---|---|---|
| Settings and saves | `~/.config/mygame/` | `%APPDATA%\mygame\` |
| Logs and crash reports | `~/.local/state/mygame/logs/` | `%LOCALAPPDATA%\mygame\logs\` |

## When it crashes on a player's computer

Ask for the crash report, which is beside the log. It lists addresses, each with the program file that it is in. The symbols of that file turn the address into a line of code. On Linux:

```sh
addr2line -f -e dist/mygame-0.1.0-linux-x64-symbols/<file>.debug <address>
```

A report from Windows names the command that reads it.

## When it runs on the wrong graphics card

Some laptops have two. On Windows the game asks for the faster one by itself. On Linux the player says so when they start it: `DRI_PRIME=1` with a Mesa driver, or `__NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia` with NVIDIA's own.
