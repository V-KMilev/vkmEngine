# vkm_compiler_runtime(<copies> <licenses>)
#
# Copies the compiler's runtime libraries beside every executable of the build tree, and sets <copies> to the copies. Without them a program fails before it can log. On Linux the libraries of a system compiler are skipped, because the system has them. Sets <licenses> to the runtime's licenses, as vkm_gather_licenses takes them.
function(vkm_compiler_runtime copies licenses)
    # The folder of libgcc.a has GCC's version for its name. The pinned Clang on Linux links the pinned GCC's libgcc.a, so it names that version too.
    execute_process(
        COMMAND ${CMAKE_CXX_COMPILER} -print-libgcc-file-name
        OUTPUT_VARIABLE _gcc
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    get_filename_component(_gcc "${_gcc}" DIRECTORY)
    get_filename_component(_gcc "${_gcc}" NAME)
    set(_gcc_source "GCC ${_gcc} at https://gcc.gnu.org/pub/gcc/releases/gcc-${_gcc}/")

    # Each row is a library, its license in cmake/licenses/ and where its source is. Only GCC's license asks for the source.
    if(MINGW)
        # The pinned GCC is built by WinLibs, from a source it changes.
        if(VKM_PINNED_TOOLCHAIN_USED)
            string(APPEND _gcc_source ", with WinLibs' changes at https://github.com/brechtsanders/winlibs_recipes")
        endif()
        set(_libraries
            "libstdc++-6.dll=gcc.txt.in=${_gcc_source}"
            "libgcc_s_seh-1.dll=gcc.txt.in=${_gcc_source}"
            "libwinpthread-1.dll=winpthreads.txt"
            "libc++.dll=libc++.txt"
            "libunwind.dll=libunwind.txt"
        )
        # MinGW-w64's own runtime is linked into every program, and its license asks for its notices beside the program.
        set(_licenses "mingw-w64=cmake/licenses/mingw-w64.txt")
    else()
        # The pinned Clang uses GCC's too, because it compiles against the pinned GCC's library.
        set(_libraries
            "libstdc++.so.6=gcc.txt.in=${_gcc_source}"
            "libgcc_s.so.1=gcc.txt.in=${_gcc_source}"
        )
        # The system may bring an older runtime for GCC's sanitizers, which can hang in a forked child. Clang links its own into each program.
        if(VKM_SANITIZE AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            list(APPEND _libraries "libasan.so.8" "libubsan.so.1" "libtsan.so.2")
        endif()
        set(_licenses "")
    endif()

    # A multi-config generator puts the executables of each build type in their own folder.
    set(_outputs ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
    get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_multi_config)
        list(TRANSFORM CMAKE_CONFIGURATION_TYPES PREPEND "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/" OUTPUT_VARIABLE _outputs)
    endif()
    list(GET _outputs 0 _installed)

    set(_copies "")
    foreach(_library ${_libraries})
        string(REPLACE "=" ";" _library ${_library})
        list(POP_FRONT _library _name _license _source)
        _vkm_find_runtime(_file ${_name})
        if(NOT _file)
            continue()
        endif()

        # Name each copy as the loader asks for it, not as the versioned file is named.
        foreach(_out ${_outputs})
            file(MAKE_DIRECTORY "${_out}")
            file(COPY_FILE "${_file}" "${_out}/${_name}" ONLY_IF_DIFFERENT)
        endforeach()
        # A tree under the sanitizers is not shipped, so their runtime has no license in its row and is not installed.
        if(NOT _license)
            continue()
        endif()
        list(APPEND _copies "${_installed}/${_name}")

        # The license of bin/libstdc++.so.6 is licenses/libstdc++.txt.
        get_filename_component(_name ${_name} NAME_WE)
        list(APPEND _licenses "${_name}=cmake/licenses/${_license}=${_source}")
    endforeach()
    set(${copies} ${_copies} PARENT_SCOPE)
    set(${licenses} ${_licenses} PARENT_SCOPE)
endfunction()

# Sets <variable> to the compiler's own copy of a library, or to nothing if it brings none.
function(_vkm_find_runtime variable name)
    set(_file "")
    if(MINGW)
        get_filename_component(_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(_dirs ${_compiler_bin})
        foreach(_root ${CMAKE_FIND_ROOT_PATH})
            list(APPEND _dirs ${_root}/bin)
        endforeach()
        foreach(_dir ${_dirs})
            if(EXISTS "${_dir}/${name}")
                set(_file "${_dir}/${name}")
                break()
            endif()
        endforeach()
    else()
        execute_process(
            COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=${name}
            OUTPUT_VARIABLE _found
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        file(REAL_PATH "${_found}" _found)
        if(EXISTS "${_found}" AND NOT _found MATCHES "^/(usr|lib)")
            set(_file "${_found}")
        endif()
    endif()
    set(${variable} "${_file}" PARENT_SCOPE)
endfunction()
