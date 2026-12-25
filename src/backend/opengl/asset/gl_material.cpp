#include "asset/gl_material.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/texture/texture.h"

#include "base/fnv1a.h"
#include "convention/gl_bindings.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_upload_id.h"

namespace Vkm::Engine {

namespace {

// Every map the forward shader can sample, and the slot it binds at.
struct MapBinding {
    MaterialMapMember handle;
    uint32_t          slot;
};
constexpr MapBinding MATERIAL_MAPS[] = {
#define VKM_MATERIAL_MAP_BINDING(key, member, slot, usage) \
    {&MaterialAsset::member, GLBindings::TextureSlots::slot},
    VKM_MATERIAL_MAPS(VKM_MATERIAL_MAP_BINDING)
#undef VKM_MATERIAL_MAP_BINDING
};

} // namespace

GLMaterial::GLMaterial(
    const MaterialAsset& material,
    Vkm::OpenGL::StreamRing& stream,
    Vkm::OpenGL::Buffer& page,
    uint32_t at
)
    : m_stream(stream)
    , m_page(page)
    , m_at(at)
{
    update(material);
}

GLMaterial::~GLMaterial() = default;

void GLMaterial::update(const MaterialAsset& material) {
    const bool layered = material.layered();

    m_uploadId    = newUploadId();
    m_type        = layered ? MaterialType::Opaque : material.type;
    m_doubleSided = material.doubleSided;
    m_layers      = material.layers;
    m_plain       = !layered
        && material.subsurface == 0.0f
        && material.transmission == 0.0f
        && material.clearcoat == 0.0f
        && material.sheenColor == glm::vec3(0.0f);

    m_textureBindings.clear();
    if (layered) setLayers(material);
    else         setMaps(material);

    MaterialUBO& data = m_data;
    data.albedo           = material.albedo;
    data.emission         = glm::vec4(material.emission, material.emissiveStrength);
    data.sheenColor       = glm::vec4(material.sheenColor, material.sheenRoughness);
    data.subsurfaceColor  = glm::vec4(material.subsurfaceColor, 0.0f);
    data.attenuationColor = glm::vec4(material.attenuationColor, material.attenuationDistance);
    data.uvTransform      = glm::vec4(material.uvScale, material.uvOffset);

    data.metallic           = material.metallic;
    data.roughness          = material.roughness;
    data.ior                = material.ior;
    data.ao                 = material.ao;
    data.normalScale        = material.normalScale;
    data.clearcoat          = material.clearcoat;
    data.clearcoatRoughness = material.clearcoatRoughness;
    data.subsurface         = material.subsurface;
    data.transmission       = material.transmission;
    data.thicknessFactor    = material.thicknessFactor;
    data.alphaCutoff        = material.alphaCutoff;
    data.type               = static_cast<int>(m_type);
    data.boxMapping         = material.boxMapping;

    // A layered one's is written with its layers' factors (readLayers()).
    if (!layered) writeBlock();
}

void GLMaterial::setMaps(const MaterialAsset& material) {
    m_layerMaps.reset();
    m_data.textureFlags = 0;
    for (const auto& map : MATERIAL_MAPS) {
        const TextureHandle& handle = material.*map.handle;
        if (!handle) continue;
        m_textureBindings.push_back({handle, map.slot});
        m_data.textureFlags |= 1 << map.slot;
    }
}

void GLMaterial::setLayers(const MaterialAsset& material) {
    // Its own maps are unread: its layers are read in their place, and their shares where its roughness map would be (shaders/opengl/include/surface.glsl).
    m_data.textureFlags = 0;
    if (material.layerWeights) m_textureBindings.push_back({material.layerWeights, GLBindings::TextureSlots::ROUGHNESS});
    if (!m_layerMaps) m_layerMaps = std::make_unique<GLLayerMaps>(GLLayerMaps::Use::Layers);
    for (size_t i = 0; i < material.layers.size(); ++i) {
        const glm::vec2 authored = material.layerTiling[i];
        const glm::vec2 tiling   = authored == glm::vec2(0.0f) ? glm::vec2(1.0f) : authored;
        m_data.layerTiling[i] = glm::vec4(tiling, 0.0f, 0.0f);
    }
}

void GLMaterial::follow(const GLAssetMirror& mirror) {
    if (m_layerMaps) readLayers(mirror);
    const uint64_t layers[] = {m_layersKey, m_layerMaps ? m_layerMaps->look() : 0};
    m_look = fnv1a64Words(layers, std::size(layers), m_uploadId);
    for (const TextureBinding& binding : m_textureBindings) {
        const uint64_t map = mirror.textureUploadId(binding.handle);
        m_look = fnv1a64Words(&map, 1, m_look);
    }
    m_cut = cutWith(mirror);
}

void GLMaterial::readLayers(const GLAssetMirror& mirror) {
    std::array<const GLMaterial*, MaterialAsset::MAX_LAYERS> copies{};
    uint64_t key = m_uploadId;
    for (size_t i = 0; i < copies.size(); ++i) {
        copies[i] = mirror.getMaterial(m_layers[i]);
        const uint64_t upload = copies[i] ? copies[i]->uploadId() : 0;
        key = fnv1a64Words(&upload, 1, key);
    }
    if (key == m_layersKey) return;
    m_layersKey = key;
    for (size_t i = 0; i < copies.size(); ++i) {
        // An empty layer is black: a share painted for it draws black.
        if (!copies[i]) {
            m_data.layerTint[i]    = glm::vec4(0.0f);
            m_data.layerSurface[i] = glm::vec4(1.0f);
            continue;
        }
        const MaterialUBO& layer = copies[i]->m_data;
        m_data.layerTint[i]    = glm::vec4(glm::vec3(layer.albedo), layer.normalScale);
        m_data.layerSurface[i] = glm::vec4(layer.ao, layer.roughness, layer.metallic, 0.0f);
    }
    writeBlock();
}

uint64_t GLMaterial::cutWith(const GLAssetMirror& mirror) const {
    const TextureHandle albedo = mapAt(GLBindings::TextureSlots::ALBEDO);
    const bool cutout = m_type == MaterialType::AlphaMask;
    const bool seeThrough = m_type == MaterialType::Transparent && (m_data.albedo.w < 1.0f || albedo || refracts());
    if (!cutout && !seeThrough) return 0;
    const uint64_t maps[] = {
        mirror.textureUploadId(albedo),
        mirror.textureUploadId(mapAt(GLBindings::TextureSlots::TRANSMISSION))
    };
    const float values[] = {
        static_cast<float>(m_data.type),
        m_data.albedo.w,
        m_data.transmission,
        m_data.alphaCutoff,
        m_data.uvTransform.x,
        m_data.uvTransform.y,
        m_data.uvTransform.z,
        m_data.uvTransform.w,
        m_data.boxMapping
    };
    // Never the zero that stands for a solid.
    return std::max<uint64_t>(fnv1a64Bytes(values, sizeof(values), fnv1a64Words(maps, std::size(maps))), 1);
}

void GLMaterial::applyFiltering(float maxAnisotropy) {
    if (m_layerMaps) m_layerMaps->setAnisotropy(maxAnisotropy);
}

TextureHandle GLMaterial::mapAt(uint32_t slot) const {
    for (const TextureBinding& binding : m_textureBindings) {
        if (binding.slot == slot) return binding.handle;
    }
    return {};
}

void GLMaterial::bind(uint32_t bindingPoint) const {
    Vkm::OpenGL::bindRange(GL_UNIFORM_BUFFER, bindingPoint, m_page.span(m_at, sizeof(MaterialUBO)));
}

void GLMaterial::bindTextures(const GLAssetMirror& mirror) const {
    bool moved = false;
    for (const auto& binding : m_textureBindings) {
        const GLTexturePlace& place = mirror.textureOrMissing(binding.handle).place();
        place.bind(binding.slot);
        int& layer = m_data.mapLayers[binding.slot / 4][binding.slot % 4];
        moved = moved || layer != static_cast<int>(place.layer);
        layer = static_cast<int>(place.layer);
    }
    if (moved) writeBlock();
    if (m_layerMaps) m_layerMaps->bind(mirror.neutralMaps());
}

void GLMaterial::writeBlock() const {
    if (!m_stream.fits(sizeof(m_data))) m_stream.endFrame();
    m_page.copyFrom(m_stream.write(&m_data, sizeof(m_data)), m_at);
}

} // namespace Vkm::Engine
