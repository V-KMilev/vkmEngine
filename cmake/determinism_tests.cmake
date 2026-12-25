# vkm_determinism_tests(<project> <hash>)
#
# Adds the determinism ctests of the project in <project>, a folder of the engine's source. vkm_physics_hash plays it for 600 ticks: at 1, 2 and 3 steps a frame on a game's pool, and at 1 step a frame on pools of 0, 1 and 2 workers, each in a process of its own. Every run must hash its bodies to <hash> and log no error.
function(vkm_determinism_tests project hash)
    get_filename_component(_name ${project} NAME)
    set(_project ${PROJECT_SOURCE_DIR}/${project})
    set(_logged_error "\\[(ERROR|FATAL)\\]")
    set(_cooked "determinism: ${_name} is cooked")
    add_test(NAME ${_cooked} COMMAND $<TARGET_FILE:vkm_cook_app> ${_project})
    set_tests_properties(${_cooked} PROPERTIES
        LABELS                  determinism
        FIXTURES_SETUP          cooked_${_name}
        FAIL_REGULAR_EXPRESSION ${_logged_error}
        TIMEOUT                 600
    )
    foreach(_run "1 default" "2 default" "3 default" "1 0" "1 1" "1 2")
        separate_arguments(_run)
        list(GET _run 0 _steps)
        list(GET _run 1 _workers)
        set(_test "determinism: ${_name} hashes as recorded at ${_steps} steps a frame on ${_workers} workers")
        add_test(NAME ${_test} COMMAND $<TARGET_FILE:vkm_physics_hash> ${_project} 600 ${_steps} ${_workers} ${hash})
        set_tests_properties(${_test} PROPERTIES
            LABELS                  determinism
            FIXTURES_REQUIRED       cooked_${_name}
            FAIL_REGULAR_EXPRESSION ${_logged_error}
            TIMEOUT                 600
        )
    endforeach()
endfunction()
