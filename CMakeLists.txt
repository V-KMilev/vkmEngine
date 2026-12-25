cmake_minimum_required(VERSION 3.28.0)

# Facts the build needs but the engine's code or tool states.
include(cmake/stated.cmake)

include(cmake/whole_clone.cmake)
vkm_check_whole_clone()

# A configure that names no compiler builds with the pinned one. This is decided before project(), the last point where a compiler can still be chosen.
option(VKM_PINNED_TOOLCHAIN "Build with a pinned compiler when no compiler is named" ON)
set(VKM_COMPILER gcc CACHE STRING "The pinned compiler a configure naming none takes: gcc or clang")
set_property(CACHE VKM_COMPILER PROPERTY STRINGS gcc clang)
if(VKM_PINNED_TOOLCHAIN AND NOT DEFINED CMAKE_TOOLCHAIN_FILE AND NOT CMAKE_CXX_COMPILER
        AND NOT DEFINED ENV{CXX} AND NOT DEFINED ENV{CC})
    set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_LIST_DIR}/cmake/pinned_toolchain.cmake)
endif()

project(vkmEngine VERSION 2.0.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "In-source builds are not supported. Configure into a subdirectory:\n"
        "  cmake -B build -G Ninja"
    )
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# A static library that is linked into a shared one must be position-independent.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The executables look for the shared engine beside them, because `vkm package` copies both out together. They are linked with the search path of an install. CMake pads a path that an install would rewrite with empty parts, and Linux's loader reads an empty part as the folder the program is started in.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(VKM_SHIPPING "Build the engine a shipped game runs on" OFF)
option(VKM_ASSERTS "Keep every VKM_ASSERT on whatever the build type, the libraries' and modules' too" ON)

# A Release build without asserts or the profiler, which keeps its debug info for reading a crash (docs/tools/building.md, "The shipping engine").
if(VKM_SHIPPING)
    add_compile_definitions(VKM_SHIPPING=1)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
    set(VKM_ASSERTS OFF CACHE BOOL "" FORCE)
    set(VKM_PROFILER OFF CACHE BOOL "" FORCE)
    add_compile_options(-g)
endif()

# An empty build type would mean no optimization and no debug info.
get_property(_vkm_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _vkm_multi_config AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
    message(STATUS "No build type specified - defaulting to RelWithDebInfo")
endif()

# Tracy stays out of builds that are timed, so a Release build carries it only when asked. A multi-config generator names no build type here, so its builds do too.
if(_vkm_multi_config OR CMAKE_BUILD_TYPE STREQUAL "Release")
    set(_vkm_profile OFF)
else()
    set(_vkm_profile ON)
endif()
if(NOT DEFINED VKM_PROFILER)
    set(VKM_PROFILER_DEFAULTED ON CACHE INTERNAL "VKM_PROFILER took the engine's default")
endif()
option(VKM_PROFILER "Enable Tracy CPU + GPU profiling" ${_vkm_profile})

# tools/vkm builds against the tree build/. Every other tree keeps the modules of the projects it builds beside its own hosts (docs/tools/building.md, "Build and run"). The paths are resolved, because the source may be reached through a link.
file(REAL_PATH "${CMAKE_SOURCE_DIR}/build" _vkm_primary_tree)
file(REAL_PATH "${CMAKE_BINARY_DIR}" _vkm_this_tree)
set(VKM_TREE_PROJECT_MODULES OFF)
if(NOT VKM_SHIPPING AND NOT _vkm_this_tree STREQUAL _vkm_primary_tree)
    set(VKM_TREE_PROJECT_MODULES ON)
endif()

# For a tree of its own (docs/tools/building.md, "Sanitizers"). They cover the submodules too, because an overrun there may come from the engine's call.
set(VKM_SANITIZE "" CACHE STRING "Comma-separated -fsanitize= list, e.g. address,undefined")
if(VKM_SANITIZE)
    add_compile_options(-fsanitize=${VKM_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=${VKM_SANITIZE})
endif()

# GCC's -O3 vectorizer miscompiles, so every target, the submodules too, vectorizes as at -O2. A gameplay module does too (cmake/gameplay_module.cmake).
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-fvect-cost-model=very-cheap)
endif()

# RelWithDebInfo keeps line tables only, which a backtrace, a profiler and perf read, and builds faster than with full debug info. Debug keeps it all, to step with locals.
add_compile_options($<$<CONFIG:RelWithDebInfo>:-g1>)

# No unused-parameter warning, because an override keeps the name of a parameter it does not read. Clang also reads the doc blocks, and a @param that names no parameter is an error.
set(_vkm_warnings
    -Wall
    -Wextra
    -Wpedantic
    -Wno-unused-parameter
    -Wshadow
    -Wformat=2
    -Wnon-virtual-dtor
    -Woverloaded-virtual
)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    list(APPEND _vkm_warnings -Werror=documentation)
endif()
add_library(vkm_warnings INTERFACE)
target_compile_options(vkm_warnings INTERFACE ${_vkm_warnings})

enable_testing()

add_subdirectory(modules)

# An SDK gives a project the same recipe (vkmEngineConfig.cmake.in), so the tests' modules and the examples are built here as a project's are.
set(VKM_ENGINE_PACKAGE ${PROJECT_NAME})
include(cmake/gameplay_module.cmake)

# The libraries a binary names, in the order it lists them.
include(cmake/build_stamp.cmake)
vkm_add_build_stamp(Log Platform Audio Network Physics OpenGL)

include(cmake/utf8_code_page.cmake)
include(cmake/precompiled_headers.cmake)

add_subdirectory(src/engine)
add_subdirectory(src/image)
add_subdirectory(src/backend/opengl)
add_subdirectory(app)

# What only authoring needs. A shipping tree builds the runtime, the server and what they load.
if(NOT VKM_SHIPPING)
    add_subdirectory(src/pipeline)
    add_subdirectory(src/editor)
    add_subdirectory(src/backend/opengl/editor)

    # The name a module links, the same one an SDK's package gives it.
    add_library(${VKM_ENGINE_PACKAGE}::vkm_core ALIAS vkm_core)

    include(cmake/tree_project.cmake)
    add_subdirectory(tests)

    # The end-to-end tests play each example (tests/e2e/examples.cpp), so their binary waits for its module.
    file(GLOB _vkm_examples CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/examples/*/CMakeLists.txt)
    foreach(_vkm_example IN LISTS _vkm_examples)
        get_filename_component(_vkm_example ${_vkm_example} DIRECTORY)
        get_filename_component(_vkm_example ${_vkm_example} NAME)
        vkm_add_tree_project(examples/${_vkm_example})
        add_dependencies(vkm_e2e_tests ${_vkm_example}_module)
    endforeach()
endif()

include(cmake/install.cmake)
include(cmake/package.cmake)
include(cmake/docs.cmake)
