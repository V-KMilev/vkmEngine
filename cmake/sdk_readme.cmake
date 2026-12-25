# vkm_write_sdk_readme(<file>)
#
# Writes the SDK's README.md, which names the systems it runs on. On Linux that is the glibc of this machine and any newer one, because a program may need functions that an older glibc lacks.
function(vkm_write_sdk_readme file)
    if(WIN32)
        set(_runs_on "64-bit Windows")
    else()
        execute_process(
            COMMAND getconf GNU_LIBC_VERSION
            OUTPUT_VARIABLE _glibc
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
        )
        set(_runs_on "Linux with ${_glibc} or newer (`ldd --version` names yours)")
    endif()
    configure_file(${CMAKE_SOURCE_DIR}/tools/install/sdk_readme.md ${file} @ONLY)
endfunction()
