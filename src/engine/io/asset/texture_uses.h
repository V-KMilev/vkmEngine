#pragma once

#include <string_view>

#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

struct ParticleEmitter;
struct SkySettings;
struct RenderSettings;

/**
 * @brief How a component reads the image that one of its fields names.
 *
 * Unless a specialization below says otherwise, as color with a blended alpha.
 *
 * @tparam Component A component with a field that names a texture.
 * @param component With its fields already read.
 * @param field     The name of the field.
 * @return The use that the texture is loaded under.
 */
template<typename Component>
TextureUse textureUseOf(const Component& component, std::string_view field) {
    static_cast<void>(component);
    static_cast<void>(field);
    return {};
}

/// The normal map is read as one, and so is the sheet of a Distortion emitter, which bends what is behind its particles.
template<>
TextureUse textureUseOf<ParticleEmitter>(const ParticleEmitter& emitter, std::string_view field);

/// As data, because the sky is light, with values above what a byte holds.
template<>
TextureUse textureUseOf<SkySettings>(const SkySettings& sky, std::string_view field);

/// As data, because the grading strip is a table of values and not a picture.
template<>
TextureUse textureUseOf<RenderSettings>(const RenderSettings& settings, std::string_view field);

} // namespace Vkm::Engine
