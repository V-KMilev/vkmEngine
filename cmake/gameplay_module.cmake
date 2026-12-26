# vkm_add_gameplay_module(<name>)
#
# Builds the calling project's src/ into the one library a host loads, in the project's bin/ or in VKM_MODULE_DIR. Both folders are named in Roots' VKM_PROJECT_FOLDERS too, and tests/cli checks that the two agree. VKM_ENGINE_PACKAGE is the CMake name of the package whose targets a module links. vkmEngineConfig.cmake sets it, and in the engine's tree it is the engine's own project.

# The module's name, its file name on this platform, and the stamp that its build writes last (vkm_finish_gameplay_module). They are stated only here, and engine.json carries them to the hosts and to vkm.
set(VKM_MODULE_NAME game)
if(WIN32)
    set(VKM_MODULE_PREFIX "")
else()
    set(VKM_MODULE_PREFIX ${CMAKE_SHARED_LIBRARY_PREFIX})
endif()
set(VKM_MODULE_FILE ${VKM_MODULE_PREFIX}${VKM_MODULE_NAME}${CMAKE_SHARED_LIBRARY_SUFFIX})
set(VKM_MODULE_STAMP ${VKM_MODULE_NAME}.built)

# vkm_gameplay_module_options(<target>)
#
# Sets what a library needs so that a host can load and unload it.
function(vkm_gameplay_module_options target)
    # Never a host, because every host loads this same file.
    target_link_libraries(${target} PRIVATE ${VKM_ENGINE_PACKAGE}::vkm_core)

    # GCC marks the statics of inline functions and templates STB_GNU_UNIQUE, and glibc never unmaps a library that has one. The second flag vectorizes as at -O2, as the engine does, because GCC's -O3 cost model compiles some loops to wrong results.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${target} PRIVATE
            -fno-gnu-unique
            -fvect-cost-model=very-cheap
        )
    endif()

    # A Release build asks for no debug info by itself, and an installed engine is one. A game's maker debugs the module, and a crash report needs its lines.
    target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:-g>)

    # The log category is set here, because a #define in a file would redefine the precompiled header's.
    target_precompile_headers(${target} PRIVATE <system/script/behavior_api.h>)
    target_compile_definitions(${target} PRIVATE VKM_LOG_CATEGORY="GAME")

    # The game's own libraries are beside the module. The engine's need no path, because the host has loaded them already and the loader matches them by name.
    set_target_properties(${target} PROPERTIES
        BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH            "$ORIGIN"
    )

    # For a code editor, which reads from compile_commands.json how each file is compiled.
    set_target_properties(${target} PROPERTIES EXPORT_COMPILE_COMMANDS ON)
endfunction()

# vkm_check_engine_version(<project dir>)
#
# Stops the configure when the engine's minor release differs from project.json's engineVersion. The engine is not ABI-stable across minor releases. compatibleEngine (io/project/project.cpp) owns the rule. This configure runs before any of the engine's programs can, so it states the rule a second time, and tests/cli checks that the two agree.
function(vkm_check_engine_version project_dir)
    set(_file ${project_dir}/project.json)
    if(NOT EXISTS ${_file})
        return()
    endif()
    # Configure again when the file is edited.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_file})

    file(READ ${_file} _json)
    string(JSON _wanted ERROR_VARIABLE _unreadable GET "${_json}" engineVersion)
    if(_unreadable OR NOT _wanted)
        return()
    endif()

    string(REGEX MATCH "^[0-9]+\\.[0-9]+" _wanted_minor "${_wanted}")
    string(REGEX MATCH "^[0-9]+\\.[0-9]+" _have_minor "${${VKM_ENGINE_PACKAGE}_VERSION}")
    if(NOT _wanted_minor STREQUAL _have_minor)
        message(FATAL_ERROR
            "${_file} was made for ${VKM_ENGINE_PACKAGE} ${_wanted}, and this is ${${VKM_ENGINE_PACKAGE}_VERSION}.\n"
            "The engine is not ABI-stable across minor releases, so a module is built against "
            "the engine it was made for. To move the project to this one, run `vkm update` "
            "in its folder."
        )
    endif()
endfunction()

# vkm_shared_libraries_of(<target> <out>)
#
# Sets <out> to the shared libraries that <target> links, itself or through another library, without the engine's own. A library that is linked as a file and not as a target is none of them, because its name does not say where a Windows DLL is.
function(vkm_shared_libraries_of target out)
    set(_shared)
    set(_seen)
    get_target_property(_linked ${target} LINK_LIBRARIES)
    while(NOT _linked STREQUAL "")
        list(POP_FRONT _linked _library)
        # How a static library names one that only its own code uses.
        string(REGEX REPLACE "^\\$<LINK_ONLY:(.+)>$" "\\1" _library "${_library}")
        if(NOT TARGET "${_library}" OR _library MATCHES "^${VKM_ENGINE_PACKAGE}::" OR _library IN_LIST _seen)
            continue()
        endif()
        list(APPEND _seen ${_library})

        get_target_property(_type ${_library} TYPE)
        if(_type STREQUAL "SHARED_LIBRARY")
            list(APPEND _shared ${_library})
        endif()
        foreach(_links LINK_LIBRARIES INTERFACE_LINK_LIBRARIES IMPORTED_LINK_DEPENDENT_LIBRARIES)
            get_target_property(_more ${_library} ${_links})
            if(_more)
                list(APPEND _linked ${_more})
            endif()
        endforeach()
    endwhile()
    set(${out} ${_shared} PARENT_SCOPE)
endfunction()

# vkm_finish_gameplay_module(<target>)
#
# Puts the project's own shared libraries beside its module after each link, and then writes the stamp, which names them for `vkm package`. The stamp comes last, so the editor loads only what is complete (ReloadWatcher).
function(vkm_finish_gameplay_module target)
    vkm_shared_libraries_of(${target} _libraries)
    set(_names)
    foreach(_library IN LISTS _libraries)
        # On Linux the loader asks for a library by the name inside it, which an imported target need not tell.
        set(_name "$<TARGET_FILE_NAME:${_library}>")
        if(NOT WIN32)
            set(_inside "$<TARGET_SONAME_FILE_NAME:${_library}>")
            set(_name "$<IF:$<BOOL:${_inside}>,${_inside},${_name}>")
        endif()
        list(APPEND _names "${_name}")
        # The module links again when the library changes, and so brings it again. On Windows the link alone would look only at the import library.
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS $<TARGET_FILE:${_library}>)
        # A program that runs holds the file on Windows, so one that did not change is left alone.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:${_library}> $<TARGET_FILE_DIR:${target}>/${_name}
            VERBATIM
        )
    endforeach()

    list(JOIN _names "\n" _names)
    set(_list ${CMAKE_CURRENT_BINARY_DIR}/${target}.libraries)
    file(GENERATE OUTPUT ${_list} CONTENT "${_names}")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy ${_list} $<TARGET_FILE_DIR:${target}>/${VKM_MODULE_STAMP}
        VERBATIM
    )
endfunction()

function(vkm_add_gameplay_module target)
    if(ARGN)
        message(FATAL_ERROR "vkm_add_gameplay_module(${target}): takes a name alone, not '${ARGN}'")
    endif()
    file(GLOB_RECURSE _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
    if(NOT _sources)
        message(FATAL_ERROR "vkm_add_gameplay_module(${target}): no .cpp under ${CMAKE_CURRENT_SOURCE_DIR}/src")
    endif()

    vkm_check_engine_version(${CMAKE_CURRENT_SOURCE_DIR})

    add_library(${target} SHARED ${_sources})
    vkm_gameplay_module_options(${target})

    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    set(_dir ${CMAKE_CURRENT_SOURCE_DIR}/bin)
    if(VKM_MODULE_DIR)
        set(_dir ${VKM_MODULE_DIR})
    endif()

    # The archive's folder too, or the Windows import libraries of two projects would collide. No debug postfix, because the host loads the module by a fixed name.
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME              ${VKM_MODULE_NAME}
        PREFIX                   "${VKM_MODULE_PREFIX}"
        DEBUG_POSTFIX            ""
        RUNTIME_OUTPUT_DIRECTORY ${_dir}
        LIBRARY_OUTPUT_DIRECTORY ${_dir}
        ARCHIVE_OUTPUT_DIRECTORY ${_dir}
    )
    # At the end of the project's CMakeLists.txt, once it has said what else the module links. A deferred call reads its arguments only then, so the name is written into it here.
    cmake_language(EVAL CODE "cmake_language(DEFER CALL vkm_finish_gameplay_module [[${target}]])")
endfunction()
