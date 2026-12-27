# Two libraries on one include root. The UI's folders are listed here, and every other file belongs to the core (docs/core/architecture.md, "The layer order").
set(_ui_folders ui preview overlays asset_editors panels chrome)
list(JOIN _ui_folders "|" _ui_alternatives)

file(GLOB_RECURSE _sources CONFIGURE_DEPENDS *.cpp)
set(_ui_sources ${_sources})
list(FILTER _ui_sources INCLUDE REGEX "^${CMAKE_CURRENT_SOURCE_DIR}/(${_ui_alternatives})/")
list(REMOVE_ITEM _sources ${_ui_sources})

# The core links no ImGui, so a core file that includes it does not compile.
add_library(vkm_editor_core STATIC ${_sources})

target_include_directories(vkm_editor_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(vkm_editor_core PUBLIC
    vkm_core
    vkm_pipeline
)
target_link_libraries(vkm_editor_core PRIVATE
    vkm_render         # the backend's editor half
    stb_image_resize   # the pictures for an agent, for agent/picture_tools.cpp
    stb_image_write    # their JPEG writer
    vkm_warnings
)

# Claude Code in the chat runs the editor's program as its hook (chat/chat.cpp).
target_compile_definitions(vkm_editor_core PRIVATE VKM_EDITOR_PROGRAM="$<TARGET_FILE_NAME:vkm_editor_app>")

vkm_precompile_headers(vkm_editor_core)

add_library(vkm_editor STATIC ${_ui_sources})

target_link_libraries(vkm_editor PUBLIC
    vkm_editor_core
    vkm_image
    imgui
)
target_link_libraries(vkm_editor PRIVATE
    vkm_render         # RenderSystem::backend(), which the headers only forward-declare
    glfw               # the window's scale and focus
    vkm_warnings
    vkm_build_info
    stb                # the PNG reader, for preview/kept_pictures.cpp
    stb_image_write    # the PNG writer, for the same file
)

# Most of the UI's files draw with ImGui.
vkm_precompile_headers(vkm_editor <imgui.h>)
