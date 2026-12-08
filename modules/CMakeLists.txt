# The engine's dependencies, each added once. Our libraries take glm, vkmLog and vkmTest from here as targets, so these come first. Third-party code is added SYSTEM, so the engine's warnings stay off it.

# Header-only: glm's library holds instantiations nothing calls.
set(GLM_BUILD_LIBRARY OFF CACHE BOOL "" FORCE)
add_subdirectory(glm SYSTEM)
# Every target sees one layout of glm's vectors. Plain x, y, z, w fields stay in registers, where glm's unions of x, r and s are copied through memory.
target_compile_definitions(glm INTERFACE
    GLM_ENABLE_EXPERIMENTAL
    GLM_FORCE_XYZW_ONLY
)

# A library's suite runs in the engine's ctest, in every tree but a shipping one.
if(VKM_SHIPPING)
    set(_vkm_library_tests OFF)
else()
    set(_vkm_library_tests ON)
endif()

# First, because every suite runs on it.
if(_vkm_library_tests)
    set(VKM_TEST_BUILD_TESTS ON CACHE BOOL "" FORCE)
    add_subdirectory(vkmTest)
endif()

set(VKM_LOG_ASSERTS ${VKM_ASSERTS} CACHE BOOL "" FORCE)
set(VKM_LOG_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmLog)

# Before the libraries that profile through its client. On localhost alone, so a game that carries it opens no port to the network.
if(VKM_PROFILER)
    set(TRACY_ON_DEMAND      ON  CACHE BOOL "" FORCE)
    set(TRACY_ONLY_LOCALHOST ON  CACHE BOOL "" FORCE)
    set(TRACY_NO_FRAME_IMAGE ON  CACHE BOOL "" FORCE)
    # Out of ALL, so its own install rules are left out. install.cmake installs what a project needs of it.
    add_subdirectory(tracy SYSTEM EXCLUDE_FROM_ALL)
    # Two results Tracy leaves unread, which GCC warns of whatever SYSTEM says.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(TracyClient PRIVATE -Wno-unused-result)
    endif()
    # Tracy's crash handler, put over ours while a capture is connected, allocates in the signal and hangs on a broken heap. Only its client source reads the define.
    target_compile_definitions(TracyClient PRIVATE TRACY_NO_CRASH_HANDLER)
endif()

# Shared, because a static one absorbed into the shared engine would be defined twice in a target that also links ImGui, a link error on Windows.
set(GLFW_LIBRARY_TYPE SHARED CACHE STRING "" FORCE)
set(VKM_PLATFORM_PROFILER ${VKM_PROFILER} CACHE BOOL "" FORCE)
set(VKM_PLATFORM_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmPlatform)

set(VKM_AUDIO_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmAudio)

set(VKM_NETWORK_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmNetwork)

set(VKM_PHYSICS_PROFILER ${VKM_PROFILER} CACHE BOOL "" FORCE)
set(VKM_PHYSICS_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmPhysics)

# A header library's implementation is compiled once, by a unit of its own here.
add_library(stb STATIC stb.c)
target_include_directories(stb SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/stb)
# GCC 15.2's jump threading miscompiles the jump into stbi__hdr_load's flat loop: a flat-stored .hdr at least 8 texels wide decodes its first row alone (tests/pipeline/import_images.cpp).
if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    target_compile_options(stb PRIVATE -fno-thread-jumps)
endif()

# Its header alone: each user compiles a private copy, with settings of its own.
add_library(stb_image_write INTERFACE)
target_include_directories(stb_image_write SYSTEM INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/stb)

add_library(stb_truetype STATIC stb_truetype.c)
target_include_directories(stb_truetype SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/stb)

# vkmOpenGL's error check reads GL's queue after every call, a round trip to the driver, so only a Debug build has it.
set(VKM_OPENGL_CHECKS "$<CONFIG:Debug>" CACHE STRING "" FORCE)
set(VKM_OPENGL_BUILD_TESTS ${_vkm_library_tests} CACHE BOOL "" FORCE)
add_subdirectory(vkmOpenGL)

add_subdirectory(json SYSTEM)

# What only authoring links, so a shipping tree configures none of it.
if(NOT VKM_SHIPPING)
    # None of it is ours, and some of it leaves what C defines on purpose, where a sanitizer build would stop: stb_image_resize copies two floats as one integer, mikktspace shifts by a whole word.
    add_compile_options(-fno-sanitize=undefined)

    # The texture cook's encoders. bc7e is two files of basis_universal at its commit 99f52d63, with their license and notice. They are optimized in a Debug build too.
    add_library(stb_image_resize STATIC stb_image_resize.c)
    target_include_directories(stb_image_resize SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/stb)

    add_library(bc7e STATIC bc7e/basisu_bc7e_scalar.cpp)
    target_include_directories(bc7e SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/bc7e)

    target_compile_options(stb_image_resize PRIVATE $<$<CONFIG:Debug>:-O2>)
    target_compile_options(bc7e             PRIVATE $<$<CONFIG:Debug>:-O2>)

    # The model importers, and MikkTSpace for the tangents that bakers bake normal maps against.
    add_library(cgltf STATIC cgltf.c)
    target_include_directories(cgltf SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/cgltf)

    add_library(ufbx STATIC ufbx/ufbx.c)
    target_include_directories(ufbx SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ufbx)

    add_library(mikktspace STATIC mikktspace/mikktspace.c)
    target_include_directories(mikktspace SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/mikktspace)

    # meshoptimizer installs itself unless told not to.
    set(MESHOPT_INSTALL OFF CACHE BOOL "" FORCE)
    add_subdirectory(meshoptimizer SYSTEM)

    add_library(imgui STATIC
        imgui/imgui.cpp
        imgui/imgui_draw.cpp
        imgui/imgui_tables.cpp
        imgui/imgui_widgets.cpp
        imgui/misc/cpp/imgui_stdlib.cpp
        imgui/backends/imgui_impl_glfw.cpp
    )

    target_include_directories(imgui SYSTEM PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/imgui
        ${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends
    )

    target_link_libraries(imgui PUBLIC glfw)

    # Apart, so only the editor's host links it.
    add_library(imgui_opengl3 STATIC imgui/backends/imgui_impl_opengl3.cpp)
    target_link_libraries(imgui_opengl3 PUBLIC imgui)
endif()
