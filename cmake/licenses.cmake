# vkm_gather_licenses(<folder> <license>...)
#
# Copies the license of every module, of every library inside one, and each <license> given into <folder>, one file each, and deletes a file the list no longer names. A license is `<name>=<file>`, or `<name>=<file>=<source>` when the file says where the source is, as @_source@. The SDK installs the folder, and `vkm package` ships it in every game. fsr1 is for the one shader the engine ports from someone else's code. The terms of mikktspace, and of a library inside another one such as lz4 in tracy, are only a comment in the code, so they were copied into files. bc7e's license asks for its notice too. The engine's own license stands for its libraries too, which hold the same file byte for byte (tests/docs/check_docs.py).
function(vkm_gather_licenses folder)
    set(_gathered "")
    foreach(_license
        "bc7e=modules/bc7e/LICENSE"
        "bc7e-notice=modules/bc7e/NOTICE"
        "cgltf=modules/cgltf/LICENSE"
        "concurrentqueue=cmake/licenses/concurrentqueue.txt"
        "fast-bvh=cmake/licenses/fast-bvh.txt"
        "fsr1=${VKM_SHADERS_FOLDER}/opengl/post/upscale/LICENSE-MIT"
        "glad=modules/vkmOpenGL/modules/glad/LICENSE"
        "glfw=modules/vkmPlatform/modules/glfw/LICENSE.md"
        "glm=modules/glm/copying.txt"
        "grisu2=cmake/licenses/grisu2.txt"
        "imgui=modules/imgui/LICENSE.txt"
        "jsmn=cmake/licenses/jsmn.txt"
        "libbacktrace=modules/tracy/public/libbacktrace/LICENSE"
        "lz4=cmake/licenses/lz4.txt"
        "meshoptimizer=modules/meshoptimizer/LICENSE.md"
        "mikktspace=cmake/licenses/mikktspace.txt"
        "miniaudio=modules/vkmAudio/modules/miniaudio/LICENSE"
        "nlohmann_json=modules/json/LICENSE.MIT"
        "opennl=cmake/licenses/opennl.txt"
        "proggyfonts=cmake/licenses/proggyfonts.txt"
        "spscqueue=cmake/licenses/spscqueue.txt"
        "stb=modules/stb/LICENSE"
        "thekla_atlas=cmake/licenses/thekla_atlas.txt"
        "tracy=modules/tracy/LICENSE"
        "ufbx=modules/ufbx/LICENSE"
        "utf8-decoder=cmake/licenses/utf8-decoder.txt"
        "${PROJECT_NAME}=LICENSE"
        "xatlas=modules/xatlas/LICENSE"
        ${ARGN}
    )
        string(REPLACE "=" ";" _license ${_license})
        list(POP_FRONT _license _name _file _source)
        if(_source)
            configure_file(${PROJECT_SOURCE_DIR}/${_file} ${folder}/${_name}.txt @ONLY)
        else()
            configure_file(${PROJECT_SOURCE_DIR}/${_file} ${folder}/${_name}.txt COPYONLY)
        endif()
        list(APPEND _gathered ${folder}/${_name}.txt)
    endforeach()

    file(GLOB _present ${folder}/*)
    list(REMOVE_ITEM _present ${_gathered})
    if(_present)
        file(REMOVE ${_present})
    endif()
endfunction()
