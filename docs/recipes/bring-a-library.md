# Bring a library

This recipe lets your game's code call a library that somebody else wrote, such as one for voice chat, for a store or for playing a video. The library then goes with the game, into the package that players get.

1. **Put its files into the project,** in a folder of their own beside `src/`. Here the library is called `voice`:

```
voice/include/voice.h
voice/linux/libvoice.so
voice/windows/voice.dll
voice/windows/voice.lib
```

2. **Name it in `CMakeLists.txt`,** below `vkm_add_gameplay_module`, and link your code with it:

```cmake
set(voice ${CMAKE_CURRENT_SOURCE_DIR}/voice)
add_library(voice SHARED IMPORTED)
target_include_directories(voice INTERFACE ${voice}/include)
if(WIN32)
    set_target_properties(voice PROPERTIES IMPORTED_LOCATION ${voice}/windows/voice.dll IMPORTED_IMPLIB ${voice}/windows/voice.lib)
else()
    set_target_properties(voice PROPERTIES IMPORTED_LOCATION ${voice}/linux/libvoice.so)
endif()
target_link_libraries(game_module PRIVATE voice)
```

3. **Include its header and call it,** in any behavior: `#include "voice.h"`.
4. **Build as always.** `vkm build` puts the library beside your module, where `vkm run`, the editor and the server find it, and `vkm package` puts it beside the game. Close the editor before you bring a newer one: on Windows it holds the file, and on Linux it goes on with the old one. `touch` a newer one that is dated before your last build, or the build takes it for the old one.

**A library that comes as source** needs less. Add its folder with `add_subdirectory(voice)`, and link the target that it makes. A static library becomes part of your module, so nothing has to go with it. On Linux it must be built for that, with its property `POSITION_INDEPENDENT_CODE` set to `ON`.

**A library that needs another one** says so. Name the other in the same way, and add `IMPORTED_LINK_DEPENDENT_LIBRARIES codec` to the properties of the first.

## Before you choose one

- **On Windows, take one with a C interface,** one whose header holds plain functions. A C++ interface works only when the library was built with [the engine's own compiler](../getting-started.md#the-toolchain-pin).
- **Read its license.** `vkm package` adds the licenses of what is in the engine, and not this one. If it asks for a notice, put the notice into the folder that you give out, or on your game's credits.

## When it does not load

The game then does not start, and the log names the library that is missing.

- **The log asks for a name with a number,** such as `libvoice.so.1`. That is the name inside the library, so give the file that name, and name it so in `CMakeLists.txt`.
- **`vkm package` says that the game borrows the library from your project's folder.** Then the library has no name inside it. Add `IMPORTED_NO_SONAME ON` to its properties.
- **`vkm package` says that it borrows some other library.** Yours needs it, or you linked it as a file. Name it as in step 2. On Windows it is often Microsoft's C++ runtime, such as `vcruntime140.dll`. A DLL without a `.lib` cannot be linked, so name it as one that yours needs, as above.
