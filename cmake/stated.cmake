# vkm_stated(<var> <file> <regex>)
#
# Reads into <var> a fact that the engine's code or its tool states: the one group of <regex> in <file>, from the engine's root. The configure stops when it is not found, and runs again when the file changes.
function(vkm_stated var file regex)
    set(_path ${CMAKE_SOURCE_DIR}/${file})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_path})
    file(STRINGS ${_path} _lines REGEX "${regex}")
    if(NOT _lines MATCHES "${regex}")
        message(FATAL_ERROR "${file} no longer states what the build reads from it: ${regex}")
    endif()
    set(${var} ${CMAKE_MATCH_1} PARENT_SCOPE)
endfunction()

# vkm finds an engine by this file before it can ask an engine anything, so vkm is what names it.
vkm_stated(VKM_ENGINE_FILE tools/vkmcli/engine.py "^ENGINE_FILE = \"([^\"]+)\"")

# The names inside the engine's folder, which has the shape of a project's.
vkm_stated(VKM_ASSETS_FOLDER src/engine/io/project/roots.h "ROW\\(assets, *\"([^\"]+)\"")
vkm_stated(VKM_COOKED_FOLDER src/engine/io/project/roots.h "ROW\\(cooked, *\"([^\"]+)\"")
vkm_stated(VKM_TABLE_FILE src/engine/io/asset/asset_folder.cpp "TABLE_FILE *= *\"([^\"]+)\"")
vkm_stated(VKM_SHADERS_FOLDER src/engine/io/project/roots.h " SHADERS_FOLDER *= *\"([^\"]+)\"")
