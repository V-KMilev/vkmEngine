#include "io/asset/texture_uses.h"

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/settings/sky_settings.h"
#include "io/project/render_settings.h"

namespace Vkm::Engine {

template<>
TextureUse textureUseOf<ParticleEmitter>(const ParticleEmitter& emitter, std::string_view field) {
    const bool normal = field == "normalMap" || emitter.blend == ParticleBlend::Distortion;
    return {normal ? TextureUsage::Normal : TextureUsage::Color, {}};
}

template<>
TextureUse textureUseOf<SkySettings>(const SkySettings&, std::string_view) {
    return {TextureUsage::Data, {}};
}

template<>
TextureUse textureUseOf<RenderSettings>(const RenderSettings&, std::string_view) {
    return {TextureUsage::Table, {}};
}

} // namespace Vkm::Engine
