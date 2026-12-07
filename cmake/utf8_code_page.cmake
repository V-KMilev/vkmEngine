# vkm_utf8_code_page(<target>)
#
# Makes the program <target> use UTF-8 as its code page on Windows (utf8_code_page.rc). Otherwise the C library's narrow calls open nothing at a path that the system's code page cannot spell.
if(WIN32)
    enable_language(RC)
endif()

function(vkm_utf8_code_page target)
    if(WIN32)
        target_sources(${target} PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/utf8_code_page.rc)
    endif()
endfunction()
