# Writes the branch, and the short commit and the version of each repository into build_stamp.h in the build tree's generated folder.
# Included, it defines vkm_add_build_stamp(<library>...), which makes the target vkm_build_stamp, run at every build, and vkm_build_info, which a target that includes the stamp links.
# Run as a script, with SOURCE_DIR, GIT, OUT, LIBRARIES and each VKM_<LIB>_VERSION, it writes the stamp, with its build date, only when a commit or the branch changed, so any other build recompiles nothing.
if(NOT CMAKE_SCRIPT_MODE_FILE)
    # The libraries in the order a binary lists them, each with the version its own project states.
    function(vkm_add_build_stamp)
        set(_versions "")
        foreach(_library ${ARGN})
            get_directory_property(_version DIRECTORY ${PROJECT_SOURCE_DIR}/modules/vkm${_library} DEFINITION PROJECT_VERSION)
            string(TOUPPER ${_library} _name)
            list(APPEND _versions -DVKM_${_name}_VERSION=${_version})
        endforeach()
        string(REPLACE ";" "," _libraries "${ARGN}")
        set(_stamp ${CMAKE_BINARY_DIR}/generated/build_stamp.h)
        find_package(Git QUIET)
        add_custom_target(vkm_build_stamp
            COMMAND ${CMAKE_COMMAND}
                -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
                -DGIT=${GIT_EXECUTABLE}
                -DOUT=${_stamp}
                -DLIBRARIES=${_libraries}
                ${_versions}
                -P ${CMAKE_CURRENT_FUNCTION_LIST_FILE}
            BYPRODUCTS ${_stamp}
            VERBATIM
        )
        add_library(vkm_build_info INTERFACE)
        target_include_directories(vkm_build_info INTERFACE ${CMAKE_BINARY_DIR}/generated)
        add_dependencies(vkm_build_info vkm_build_stamp)
    endfunction()
    return()
endif()

function(git_output dir variable default)
    set(_value "${default}")
    if(GIT AND EXISTS "${dir}")
        execute_process(
            COMMAND ${GIT} ${ARGN}
            WORKING_DIRECTORY ${dir}
            OUTPUT_VARIABLE _out
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )
        if(_out)
            set(_value "${_out}")
        endif()
    endif()
    set(${variable} "${_value}" PARENT_SCOPE)
endfunction()

git_output("${SOURCE_DIR}" _branch "unknown" rev-parse --abbrev-ref HEAD)
git_output("${SOURCE_DIR}" _commit "00000000" rev-parse --short=8 HEAD)
set(_lines
    "#define APP_BRANCH \"${_branch}\"\n"
    "#define APP_COMMIT_HASH \"${_commit}\"\n"
)
# X(name, version, commit) for each library, in one list that every reader expands.
string(REPLACE "," ";" _libraries "${LIBRARIES}")
set(_rows "")
foreach(_module ${_libraries})
    string(TOUPPER ${_module} _name)
    git_output("${SOURCE_DIR}/modules/vkm${_module}" _hash "00000000" rev-parse --short=8 HEAD)
    list(APPEND _rows "    X(\"vkm${_module}\", \"${VKM_${_name}_VERSION}\", \"${_hash}\")")
endforeach()
string(REPLACE ";" " \\\n" _rows "${_rows}")
list(APPEND _lines "#define VKM_LIBRARIES(X) \\\n${_rows}\n")
string(CONCAT _stamp ${_lines})

# The date is the last line. What is above it decides whether the file is written again.
set(_head "#pragma once\n\n// Written by cmake/build_stamp.cmake when a commit or a branch changes it.\n")
if(EXISTS "${OUT}")
    file(READ "${OUT}" _old)
    string(FIND "${_old}" "#define APP_BUILD_DATE" _at)
    if(_at GREATER_EQUAL 0)
        string(SUBSTRING "${_old}" 0 ${_at} _old)
    endif()
    if("${_old}" STREQUAL "${_head}${_stamp}")
        return()
    endif()
endif()
string(TIMESTAMP _date "%Y-%m-%d %H:%M:%S" UTC)
file(WRITE "${OUT}" "${_head}${_stamp}#define APP_BUILD_DATE \"${_date}\"\n")
