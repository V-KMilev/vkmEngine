# vkm_utf8_code_page(<target>)
#
# Makes the program <target> use UTF-8 as its code page on Windows (utf8_code_page.rc). Otherwise the C library's narrow calls open nothing at a path that the system's code page cannot spell.
if(WIN32)
    enable_language(RC)
endif()

function(vkm_utf8_code_page target)
    if(WIN32)
        set(_script ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/utf8_code_page.rc)
        # CMake does not see what a resource script reads.
        set_source_files_properties(${_script} PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/utf8.manifest)
        target_sources(${target} PRIVATE ${_script})
    endif()
endfunction()
