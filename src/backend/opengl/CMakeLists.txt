# The OpenGL backend, without what only authoring asks for (editor/).
file(GLOB_RECURSE _sources CONFIGURE_DEPENDS *.cpp)
list(FILTER _sources EXCLUDE REGEX "^${CMAKE_CURRENT_SOURCE_DIR}/editor/")

add_library(vkm_backend_gl STATIC ${_sources})

target_include_directories(vkm_backend_gl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(vkm_backend_gl PUBLIC
    vkm_opengl
    vkm_render
    vkm_image
)
target_link_libraries(vkm_backend_gl PRIVATE
    glfw               # the window surface: context hints, swap
    vkm_warnings
)

vkm_precompile_headers(vkm_backend_gl)
