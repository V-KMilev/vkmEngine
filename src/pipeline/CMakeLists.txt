# vkm_pipeline turns source art into cooked assets. The runtime never links it.
file(GLOB_RECURSE _sources CONFIGURE_DEPENDS *.cpp)

add_library(vkm_pipeline STATIC ${_sources})

target_include_directories(vkm_pipeline PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

target_link_libraries(vkm_pipeline PUBLIC
    vkm_core
    vkm_image
)
target_link_libraries(vkm_pipeline PRIVATE
    cgltf
    ufbx
    mikktspace
    meshoptimizer
    xatlas
    stb
    stb_image_resize
    stb_truetype
    bc7e
    vkm_warnings
)

vkm_precompile_headers(vkm_pipeline)

# The BC4/BC5 encoder is optimized in a Debug build too, like the other inner loops of the cook (modules/CMakeLists.txt). It skips the precompiled headers, which Clang refuses at another optimization level.
set_source_files_properties(cook/texture/bc4_encoder.cpp PROPERTIES
    COMPILE_OPTIONS $<$<CONFIG:Debug>:-O2>
    SKIP_PRECOMPILE_HEADERS ON
)

# xatlas is built here, with the pipeline's own trigonometry and sort (mesh/xatlas_portable.h) and no fused multiply-add, so that an unwrap gives the same result on every platform. It is optimized in a Debug build too. Its own threads are off, because the cook unwraps a mesh on each of its workers.
set(_xatlas_unit ${CMAKE_CURRENT_BINARY_DIR}/xatlas_unit.cpp)
file(CONFIGURE OUTPUT ${_xatlas_unit} CONTENT "#include \"mesh/xatlas_portable.h\"\n#include \"xatlas.cpp\"\n")
add_library(xatlas STATIC ${_xatlas_unit})
target_include_directories(xatlas SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/modules/xatlas/source/xatlas)
target_include_directories(xatlas PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(xatlas PRIVATE XA_MULTITHREADED=0)
target_link_libraries(xatlas PRIVATE glm)
target_compile_options(xatlas PRIVATE
    -ffp-contract=off
    -fno-sanitize=undefined  # As modules/CMakeLists.txt does, for a call through another function type.
    $<$<CONFIG:Debug>:-O2>
)
