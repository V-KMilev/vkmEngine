# Every source of src/engine except the render system's (system/render/). It is a shared library, so a gameplay module and its host use one copy of the engine (docs/tools/building.md, "CMake targets").
file(GLOB_RECURSE _sources CONFIGURE_DEPENDS *.cpp)
list(FILTER _sources EXCLUDE REGEX "^${CMAKE_CURRENT_SOURCE_DIR}/system/render/")

add_library(vkm_core SHARED ${_sources})

set_target_properties(vkm_core PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)

# Include paths start here, as in "ecs/scene.h".
target_include_directories(vkm_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:include>
)

target_link_libraries(vkm_core PUBLIC
    glm
    vkm_log
    nlohmann_json
)
target_link_libraries(vkm_core PRIVATE
    vkm_warnings
)

target_compile_features(vkm_core PUBLIC cxx_std_17)

vkm_precompile_headers(vkm_core)

# CMake's own definition adds --push-state, which the pinned Clang's lld refuses for MinGW. GNU ld and lld both take --whole-archive alone.
set(CMAKE_CXX_LINK_LIBRARY_USING_WHOLE_ARCHIVE "LINKER:--whole-archive" "<LINK_ITEM>" "LINKER:--no-whole-archive")
set(CMAKE_CXX_LINK_LIBRARY_USING_WHOLE_ARCHIVE_SUPPORTED TRUE)

# Linked whole, because a gameplay module and the tests reach functions that the engine itself never calls. Linked privately, because a consumer that linked one again would hold its code twice, an error on Windows. Their include paths are passed on.
foreach(_library vkm_platform vkm_audio vkm_network vkm_physics)
    target_link_libraries(vkm_core PRIVATE $<LINK_LIBRARY:WHOLE_ARCHIVE,${_library}>)
    target_include_directories(vkm_core PUBLIC $<TARGET_PROPERTY:${_library},INTERFACE_INCLUDE_DIRECTORIES>)
endforeach()

# A host refuses a module that reports another version (vkmModuleEngineVersion). The engine's name is the project's, stated only here. The file that VKM_ENGINE_FILE names says where the engine's folder is (Roots::engineRoot), so no path is compiled in.
target_compile_definitions(vkm_core PUBLIC
    VKM_ENGINE_NAME="${PROJECT_NAME}"
    VKM_ENGINE_VERSION="${PROJECT_VERSION}"
    VKM_ENGINE_FILE="${VKM_ENGINE_FILE}"
)

# The compiler must not fuse a multiply and an add into one step, because that changes the result. Public, so a gameplay module predicted on both ends of a session computes the same (docs/tools/building.md, "Compiler flags").
target_compile_options(vkm_core PUBLIC
    -ffp-contract=off
)

# A gameplay module built against a shipping engine keeps its debug info, as the engine does.
if(VKM_SHIPPING)
    target_compile_options(vkm_core PUBLIC -g)
endif()

# Linked privately like the four libraries above. A consumer's PROFILE_ macro compiles a zone only where all of the client's options are defined, so the definitions are passed on.
if(VKM_PROFILER)
    target_compile_definitions(vkm_core PUBLIC
        VKM_PROFILER=1
        $<TARGET_PROPERTY:TracyClient,INTERFACE_COMPILE_DEFINITIONS>
    )
    target_link_libraries(vkm_core PRIVATE TracyClient)
    target_include_directories(vkm_core SYSTEM PUBLIC
        $<TARGET_PROPERTY:TracyClient,INTERFACE_INCLUDE_DIRECTORIES>
    )
endif()

add_subdirectory(system/render)
