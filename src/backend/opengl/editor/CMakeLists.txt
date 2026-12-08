# GLBackend with what only authoring asks of it, such as the previews. No host but the editor links it.
add_library(vkm_backend_gl_editor STATIC
    gl_editor_backend.cpp
    gl_preview.cpp
    gl_studio.cpp
)

target_link_libraries(vkm_backend_gl_editor PUBLIC
    vkm_backend_gl
    imgui_opengl3      # ImGui's OpenGL renderer, and ImGui with its GLFW glue
)
target_link_libraries(vkm_backend_gl_editor PRIVATE
    glfw               # the detached windows' contexts
    vkm_warnings
)
