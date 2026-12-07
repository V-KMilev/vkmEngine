# vkm_gather_licenses(<folder>)
#
# Copies the license of every module into <folder>, one file each, and deletes a file the list no longer names. The SDK installs the folder, and `vkm package` ships it in every game.
# fsr1 is for the one shader the engine ports from someone else's code.
# mikktspace's terms are only a comment in its header, so they were copied into a file.
# The engine's own license stands for its libraries too, which hold the same file byte for byte (tests/docs/check_docs.py).
function(vkm_gather_licenses folder)
    set(_gathered "")
    foreach(_license
        "bc7e=modules/bc7e/LICENSE"
        "cgltf=modules/cgltf/LICENSE"
        "fsr1=${VKM_SHADERS_FOLDER}/opengl/post/upscale/LICENSE-MIT"
        "glad=modules/vkmOpenGL/modules/glad/LICENSE"
        "glfw=modules/vkmPlatform/modules/glfw/LICENSE.md"
        "glm=modules/glm/copying.txt"
        "imgui=modules/imgui/LICENSE.txt"
        "meshoptimizer=modules/meshoptimizer/LICENSE.md"
        "mikktspace=cmake/licenses/mikktspace.txt"
        "miniaudio=modules/vkmAudio/modules/miniaudio/LICENSE"
        "nlohmann_json=modules/json/LICENSE.MIT"
        "stb=modules/stb/LICENSE"
        "tracy=modules/tracy/LICENSE"
        "ufbx=modules/ufbx/LICENSE"
        "${PROJECT_NAME}=LICENSE"
        "xatlas=modules/xatlas/LICENSE"
    )
        string(REPLACE "=" ";" _license ${_license})
        list(GET _license 0 _name)
        list(GET _license 1 _file)
        configure_file(${PROJECT_SOURCE_DIR}/${_file} ${folder}/${_name}.txt COPYONLY)
        list(APPEND _gathered ${folder}/${_name}.txt)
    endforeach()

    file(GLOB _present ${folder}/*)
    list(REMOVE_ITEM _present ${_gathered})
    if(_present)
        file(REMOVE ${_present})
    endif()
endfunction()
