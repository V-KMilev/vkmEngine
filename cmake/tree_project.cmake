# vkm_add_tree_project(<folder>)
#
# Adds the project in <folder> of the engine's source, an example or one the tests read, built as against an SDK. Its module is the target <the folder's name>_module.
# The module has the engine's warnings, which a user's project does not. Every tree but build/ keeps it beside its own hosts (VKM_TREE_PROJECT_MODULES), at <folder> under them.
function(vkm_add_tree_project folder)
    get_filename_component(_name ${folder} NAME)
    add_subdirectory(${PROJECT_SOURCE_DIR}/${folder})
    target_link_libraries(${_name}_module PRIVATE vkm_warnings)
    if(VKM_TREE_PROJECT_MODULES)
        set(_dir ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${folder})
        set_target_properties(${_name}_module PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${_dir}
            LIBRARY_OUTPUT_DIRECTORY ${_dir}
            ARCHIVE_OUTPUT_DIRECTORY ${_dir}
        )
        set_property(GLOBAL APPEND PROPERTY VKM_TREE_PROJECTS ${folder})
    endif()
endfunction()
