# vkm_add_host(<name> <source>...)
#
# Adds the host vkm_<name>, installed beside the engine. Its target is vkm_<name>_app, because vkm_editor is the name of a library too.
include(GNUInstallDirs)

function(vkm_add_host name)
    add_executable(vkm_${name}_app ${ARGN})
    set(_file vkm_${name})
    set_target_properties(vkm_${name}_app PROPERTIES OUTPUT_NAME ${_file})
    set_property(GLOBAL APPEND PROPERTY VKM_HOSTS "${name}=${_file}")
    target_link_libraries(vkm_${name}_app PRIVATE
        vkm_app
        vkm_warnings
    )
    vkm_utf8_code_page(vkm_${name}_app)
    install(TARGETS vkm_${name}_app RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endfunction()
