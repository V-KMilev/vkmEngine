#pragma once

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"

namespace Vkm::Engine {

/**
 * @brief The programs that bring assets up, one of each, which every mirror borrows.
 *
 * Made before the mirrors, so the driver builds them first.
 */
struct GLAssetPrograms {
    Vkm::OpenGL::ComputeShader layerCopy{"offline/layer_maps"};  ///< Fills a layered material's arrays (GLLayerMaps).
    Vkm::OpenGL::Shader        levels{"offline/page_level"};     ///< Draws a page's level from the one above (GLTexturePages::build()).
};

} // namespace Vkm::Engine
