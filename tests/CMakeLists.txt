# The engine's tests, written on vkmTest (docs/tools/testing.md, "Tests"). vkm_engine_tests needs no GPU and no display, and the end-to-end tests (e2e/, play/) and the GPU tests (render/<api>/) are binaries of their own.
include(${PROJECT_SOURCE_DIR}/cmake/fixture_module.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/determinism_tests.cmake)

# What every test binary is built on. Its include root is this folder ("harness/world.h").
add_library(vkm_engine_harness OBJECT
    harness/art.cpp
    harness/game.cpp
    harness/gltf.cpp
    harness/hooks.cpp
    harness/lockstep.cpp
    harness/projects.cpp
    harness/world.cpp
)
target_include_directories(vkm_engine_harness PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vkm_engine_harness PUBLIC
    vkm_app
    vkm_test
)
target_link_libraries(vkm_engine_harness PRIVATE
    stb_image_write    # for harness/art.cpp
    vkm_warnings
)
# stb's JPEG writer shifts negative numbers, where a sanitizer build would stop.
set_source_files_properties(harness/art.cpp PROPERTIES COMPILE_OPTIONS -fno-sanitize=undefined)
# A world draws with the engine's own files, so a suite that is built alone cooks them too.
add_dependencies(vkm_engine_harness vkm_engine_assets)
# A test's own code runs briefly, so it compiles at -O1, which builds faster and runs the suites as fast. The engine it links keeps its flags, and a sanitizer tree keeps its own.
if(NOT VKM_SANITIZE)
    target_compile_options(vkm_engine_harness PUBLIC $<$<CONFIG:Release,RelWithDebInfo>:-O1>)
endif()

# The projects the tests read (harness testProjects), built as the examples are. They are never installed or packaged.
set(_projects tests/projects)
vkm_add_tree_project(${_projects}/stress)
target_compile_definitions(vkm_engine_harness PRIVATE VKM_TEST_PROJECTS="${PROJECT_SOURCE_DIR}/${_projects}")

# Whether this tree is the one tools/vkm builds against, which keeps no project's module beside its hosts (harness isPrimaryTree).
if(_vkm_this_tree STREQUAL _vkm_primary_tree)
    target_compile_definitions(vkm_engine_harness PRIVATE VKM_TEST_PRIMARY_TREE=1)
else()
    target_compile_definitions(vkm_engine_harness PRIVATE VKM_TEST_PRIMARY_TREE=0)
endif()

file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/backend/*/*.cpp)
list(FILTER _sources EXCLUDE REGEX "/tests/(harness|fixture|determinism|e2e|play)/")

# The gameplay modules of tests/fixture/ that a binary loads once it links this.
add_library(vkm_test_fixtures INTERFACE)
target_compile_definitions(vkm_test_fixtures INTERFACE
    VKM_TEST_MODULE_DIR="$<TARGET_FILE_DIR:vkm_fixture_game_v1>"
    VKM_TEST_MODULE_PREFIX="$<TARGET_FILE_PREFIX:vkm_fixture_game_v1>"
    VKM_TEST_MODULE_SUFFIX="$<TARGET_FILE_SUFFIX:vkm_fixture_game_v1>"
)
# `game` is built twice, so a test can see that a reload runs the new build. The others are modules that a host refuses or plays only offline.
vkm_fixture_module(game_v1 game.cpp VKM_FIXTURE_BUILD=1)
vkm_fixture_module(game_v2 game.cpp VKM_FIXTURE_BUILD=2)
vkm_gameplay_module_options(vkm_fixture_game_v1)
vkm_gameplay_module_options(vkm_fixture_game_v2)
vkm_fixture_module(game_stale refused.cpp VKM_FIXTURE_VERSION="0.0.0" VKM_FIXTURE_REGISTERS)
vkm_fixture_module(game_unversioned refused.cpp VKM_FIXTURE_REGISTERS)
vkm_fixture_module(game_unregistering refused.cpp VKM_FIXTURE_VERSION=VKM_ENGINE_VERSION)
vkm_fixture_module(game_offline refused.cpp VKM_FIXTURE_VERSION=VKM_ENGINE_VERSION VKM_FIXTURE_REGISTERS)

add_executable(vkm_engine_tests
    ${_sources}
)
target_link_libraries(vkm_engine_tests PRIVATE
    vkm_bench          # tests/app/bench.cpp runs the runtime's bench
    vkm_engine_harness
    vkm_test_fixtures
    vkm_editor
    vkm_pipeline
    vkm_image
    vkm_render
    vkm_backend_gl     # the backend's parts that need no device (backend/<api>/)
    glfw               # has a null platform, on which a window needs no display (app/present.cpp)
    vkm_warnings
)
# A relative path, such as a shader's, resolves in the source tree.
vkm_discover_tests(vkm_engine_tests engine WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
target_compile_definitions(vkm_engine_tests PRIVATE
    VKM_TEST_EXECUTABLE_SUFFIX="${CMAKE_EXECUTABLE_SUFFIX}"
    VKM_TEST_EDITOR_DIR="$<TARGET_PROPERTY:vkm_editor,SOURCE_DIR>"  # for a test that reads the editor's sources
)
# The hook that a test of the chat has run.
add_dependencies(vkm_engine_tests vkm_editor_app)
vkm_precompile_headers(vkm_engine_tests)

# The end-to-end tests run the hosts (e2e/) and play whole games of the examples (play/), so they have a binary of their own and no unit test waits for the other hosts and the games to build. The examples' bench plans are read as the runtime reads them.
file(GLOB _e2e_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/e2e/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/play/*.cpp)
if(WIN32)
    # Its rules are the same on every system.
    list(FILTER _e2e_sources EXCLUDE REGEX "/play/paintball\\.cpp$")
endif()
add_executable(vkm_e2e_tests
    ${_e2e_sources}
)
target_link_libraries(vkm_e2e_tests PRIVATE
    vkm_bench
    vkm_engine_harness
    vkm_test_fixtures
    vkm_pipeline
    vkm_image
    vkm_render
    vkm_warnings
)
target_include_directories(vkm_e2e_tests PRIVATE ${PROJECT_SOURCE_DIR}/examples)
vkm_discover_tests(vkm_e2e_tests engine LABELS e2e WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
add_dependencies(vkm_e2e_tests vkm_cook_app vkm_runtime_app vkm_server_app)
target_compile_definitions(vkm_e2e_tests PRIVATE
    VKM_TEST_HOST_DIR="$<TARGET_FILE_DIR:vkm_cook_app>"
    VKM_TEST_COOK="$<TARGET_FILE:vkm_cook_app>"
    VKM_TEST_RUNTIME="$<TARGET_FILE:vkm_runtime_app>"
    VKM_TEST_SERVER="$<TARGET_FILE:vkm_server_app>"
    VKM_TEST_EXECUTABLE_SUFFIX="${CMAKE_EXECUTABLE_SUFFIX}"
    VKM_TEST_SELF="$<TARGET_FILE:vkm_e2e_tests>"  # this binary, for a test that runs itself again
)
vkm_precompile_headers(vkm_e2e_tests)

# Record the new hash here when a change is meant to move a body or alters how the hash is taken.
add_executable(vkm_physics_hash ${CMAKE_CURRENT_SOURCE_DIR}/determinism/physics_hash.cpp)
target_link_libraries(vkm_physics_hash PRIVATE
    vkm_app
    vkm_warnings
)
vkm_utf8_code_page(vkm_physics_hash)
add_dependencies(vkm_physics_hash stress_module)
vkm_determinism_tests(${_projects}/stress e1ba6d794b96bf84)

# Every file of tests/cli/ is a ctest, except a helper, whose name starts with `_`.
find_package(Python3 3.8 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    target_compile_definitions(vkm_e2e_tests PRIVATE VKM_TEST_PYTHON="${Python3_EXECUTABLE}")
    target_compile_definitions(vkm_engine_tests PRIVATE VKM_TEST_PYTHON="${Python3_EXECUTABLE}")
    file(GLOB _cli_tests CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/cli/*.py)
    list(FILTER _cli_tests EXCLUDE REGEX "/_[^/]*$")
    foreach(_test IN LISTS _cli_tests)
        get_filename_component(_name ${_test} NAME_WE)
        add_test(NAME "cli: ${_name}" COMMAND ${Python3_EXECUTABLE} ${_test})
        set_tests_properties("cli: ${_name}" PROPERTIES
            LABELS           cli
            SKIP_RETURN_CODE 77
            TIMEOUT          600
            ENVIRONMENT      "VKM_TEST_BUILD=${CMAKE_BINARY_DIR};VKM_TEST_SCRATCH=${CMAKE_BINARY_DIR}/test_scratch/cli"
        )
    endforeach()

    add_test(NAME "docs: the docs and the tree agree"
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/docs/check_docs.py ${PROJECT_SOURCE_DIR})
    set_tests_properties("docs: the docs and the tree agree" PROPERTIES LABELS docs TIMEOUT 600)
endif()

# In a multi-config tree that kept VKM_PROFILER's default, no build type carries Tracy.
get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(CMAKE_NM AND _multi_config AND VKM_PROFILER_DEFAULTED)
    vkm_test_calls("build: a multi-config build carries no Tracy unless asked" vkm_core "tracy::" CALLED OFF)
endif()

add_subdirectory(render/opengl)
