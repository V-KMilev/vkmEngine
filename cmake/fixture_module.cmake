# vkm_fixture_module(<name> <source> [<definition>...])
#
# Builds tests/fixture/<source> with the <definition>s as a gameplay module <name>, which a test binary that links vkm_test_fixtures loads. It goes into the build tree's test_fixtures/ and not into bin/, because `vkm package` carries bin/ into a game.
function(vkm_fixture_module name source)
    set(_module vkm_fixture_${name})
    add_library(${_module} MODULE ${PROJECT_SOURCE_DIR}/tests/fixture/${source})
    target_compile_definitions(${_module} PRIVATE ${ARGN})
    target_link_libraries(${_module} PRIVATE vkm_core vkm_warnings)
    set_target_properties(${_module} PROPERTIES
        OUTPUT_NAME              ${name}
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_fixtures
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/test_fixtures
    )
    if(WIN32)
        set_target_properties(${_module} PROPERTIES PREFIX "")
    endif()
    add_dependencies(vkm_test_fixtures ${_module})
endfunction()
