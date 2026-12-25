# vkm_compiler_runtime(<variable>)
#
# Copies the compiler's runtime libraries beside every executable of the build tree, and sets <variable> to the copies. Without them a program fails before it can log. On Linux the libraries of a system compiler are skipped, because the system has them.
function(vkm_compiler_runtime variable)
    set(_names "")
    set(_files "")
    if(MINGW)
        get_filename_component(_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(_dirs ${_compiler_bin})
        foreach(_root ${CMAKE_FIND_ROOT_PATH})
            list(APPEND _dirs ${_root}/bin)
        endforeach()
        foreach(_name libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll libc++.dll libunwind.dll)
            foreach(_dir ${_dirs})
                if(EXISTS "${_dir}/${_name}")
                    list(APPEND _names ${_name})
                    list(APPEND _files "${_dir}/${_name}")
                    break()
                endif()
            endforeach()
        endforeach()
    else()
        # The pinned Clang uses GCC's too, because it compiles against the pinned GCC's library.
        foreach(_name libstdc++.so.6 libgcc_s.so.1)
            execute_process(
                COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=${_name}
                OUTPUT_VARIABLE _found
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            file(REAL_PATH "${_found}" _found)
            if(EXISTS "${_found}" AND NOT _found MATCHES "^/(usr|lib)")
                list(APPEND _names ${_name})
                list(APPEND _files "${_found}")
            endif()
        endforeach()
    endif()

    # A multi-config generator puts the executables of each build type in their own folder.
    set(_outputs ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
    get_property(_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(_multi_config)
        list(TRANSFORM CMAKE_CONFIGURATION_TYPES PREPEND "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/" OUTPUT_VARIABLE _outputs)
    endif()
    list(GET _outputs 0 _installed)

    # Name each copy as the loader asks for it, not as the versioned file is named.
    set(_copies "")
    foreach(_name _file IN ZIP_LISTS _names _files)
        foreach(_out ${_outputs})
            file(MAKE_DIRECTORY "${_out}")
            file(COPY_FILE "${_file}" "${_out}/${_name}" ONLY_IF_DIFFERENT)
        endforeach()
        # A tree under the sanitizers is not shipped, so their runtime has no license in its row and is not installed.
        if(NOT _license)
            continue()
        endif()
        list(APPEND _copies "${_installed}/${_name}")
    endforeach()
    set(${variable} ${_copies} PARENT_SCOPE)
endfunction()
