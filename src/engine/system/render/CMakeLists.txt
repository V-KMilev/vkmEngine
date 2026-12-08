# The render system and the seam to a backend, apart because the cook and a gameplay module do not link it (docs/core/architecture.md, "The layer order").
file(GLOB_RECURSE _sources CONFIGURE_DEPENDS *.cpp)

add_library(vkm_render SHARED ${_sources})

set_target_properties(vkm_render PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)

target_link_libraries(vkm_render PUBLIC
    vkm_core
)
target_link_libraries(vkm_render PRIVATE
    stb_image_write    # for the screenshot
    vkm_warnings
)
