#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/ui/ui_shape.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_ref.h"

namespace Vkm::Engine {

/**
 * @brief Fills the rectangle of its element with a color, or with a texture multiplied by it.
 */
struct UIImage {
    glm::vec4              color = {1.0f, 1.0f, 1.0f, 1.0f};
    UIShape                shape;
    AssetRef<TextureAsset> texture;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIImage)
    VKM_F(color, "The tint, or the fill with no texture")
    VKM_F(shape, "Corners, edge and fade; flat at its defaults")
    VKM_F(texture, "The picture stretched over it; none fills with the color")
VKM_REFLECT_END()
