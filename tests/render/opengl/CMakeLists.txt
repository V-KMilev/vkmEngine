# The GPU tests, drawn through GLBackend into an EGL surface (gpu.h). With no device a test is skipped, or fails when VKM_GPU_REQUIRED=1.
find_package(OpenGL QUIET COMPONENTS EGL)
if(TARGET OpenGL::EGL)
    file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
    add_executable(vkm_render_tests ${_sources})
    # The pipeline cooks the fixed room's lightmap unwrap; the editor frames the previews.
    target_link_libraries(vkm_render_tests PRIVATE
        vkm_engine_harness
        vkm_backend_gl_editor
        vkm_editor
        vkm_pipeline
        vkm_image
        vkm_render
        stb
        OpenGL::EGL
        vkm_warnings
    )
    vkm_discover_tests(vkm_render_tests engine LABELS gpu WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    vkm_precompile_headers(vkm_render_tests)
endif()
