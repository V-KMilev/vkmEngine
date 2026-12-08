# The files directly in app/, with an include root of their own ("engine.h"). A game's module never links them.
add_library(vkm_app STATIC
    engine.cpp
    engine_app.cpp
    host.cpp
    host_boot.cpp
)
target_include_directories(vkm_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(vkm_app PUBLIC
    vkm_core
)
target_link_libraries(vkm_app PRIVATE
    vkm_build_info
    vkm_render
    vkm_warnings
)

# The runtime's bench, compiled once for the runtime and for the tests that run it.
add_library(vkm_bench STATIC
    runtime/bench_system.cpp
)
target_link_libraries(vkm_bench PUBLIC
    vkm_app
)
target_link_libraries(vkm_bench PRIVATE
    vkm_build_info  # the bench report says what build measured it
    vkm_render
    vkm_warnings
)

include(${PROJECT_SOURCE_DIR}/cmake/host.cmake)

# Windowed programs on Windows, so no terminal opens with them.
vkm_add_host(runtime
    runtime/main.cpp
)
set_target_properties(vkm_runtime_app PROPERTIES WIN32_EXECUTABLE ON)
target_link_libraries(vkm_runtime_app PRIVATE
    vkm_bench
    vkm_render
    vkm_image
    vkm_backend_gl
)

vkm_add_host(server
    server/main.cpp
)
target_link_libraries(vkm_server_app PRIVATE
    vkm_render
)

if(NOT VKM_SHIPPING)
    vkm_add_host(cook
        cook/main.cpp
        cook/questions.cpp
    )
    target_link_libraries(vkm_cook_app PRIVATE
        vkm_pipeline
    )

    vkm_add_host(editor
        editor/main.cpp
    )
    set_target_properties(vkm_editor_app PROPERTIES WIN32_EXECUTABLE ON)
    target_link_libraries(vkm_editor_app PRIVATE
        vkm_render
        vkm_image
        vkm_pipeline
        vkm_backend_gl_editor
        vkm_editor
    )
endif()
