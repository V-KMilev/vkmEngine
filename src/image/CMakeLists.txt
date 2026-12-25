# Decodes the images that a host opens by path: a project's icon and the start screen's pictures. The importers of textures are in vkm_pipeline.
file(GLOB _sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_library(vkm_image STATIC ${_sources})

target_include_directories(vkm_image PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(vkm_image PUBLIC
    vkm_core
)
target_link_libraries(vkm_image PRIVATE
    stb
    vkm_warnings
)
