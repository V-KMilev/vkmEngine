# vkm_check_whole_clone()
#
# Stops the configure of a clone that lacks its libraries or its art, and says how to get them. Call it before project(), which fetches a compiler first.
function(vkm_check_whole_clone)
    # This one is a library's own, which an update that is not recursive leaves out.
    if(NOT EXISTS ${CMAKE_SOURCE_DIR}/modules/vkmPlatform/modules/glfw/CMakeLists.txt)
        message(FATAL_ERROR
            "The libraries under modules/ are not all in this clone. Get them with:\n"
            "  git submodule update --init --recursive"
        )
    endif()

    # Without Git LFS a clone holds a few lines of text in place of each file of its art.
    file(GLOB_RECURSE _art ${CMAKE_SOURCE_DIR}/${VKM_ASSETS_FOLDER}/*)
    foreach(_file ${_art})
        file(READ ${_file} _head LIMIT 23)
        if(_head MATCHES "^version https://git-lfs")
            message(FATAL_ERROR
                "The engine's art is not in this clone: ${_file} is only Git LFS's pointer to it. Install Git LFS, and get the art with:\n"
                "  git lfs install\n"
                "  git lfs pull"
            )
        endif()
    endforeach()
endfunction()
