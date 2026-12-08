#define VKM_LOG_CATEGORY "BACKEND::GL"

#include "asset/gl_layer_maps.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include <glm/glm.hpp>

#include "vkm_log/logger.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_id.h"
#include "asset/gl_upload_sizes.h"
#include "base/fnv1a.h"
#include "convention/gl_bindings.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t LAYERS_UNITS[GLLayerMaps::ARRAYS] = {
    GLBindings::LayerTextureSlots::COLOR,
    GLBindings::LayerTextureSlots::SURFACE,
};  ///< The units the LAYERED programs read the arrays on, in the arrays' order.

constexpr uint32_t DECALS_UNITS[GLLayerMaps::ARRAYS] = {
    GLBindings::DecalTextureSlots::COLOR,
    GLBindings::DecalTextureSlots::SURFACE,
};  ///< The units the forward programs read the decals' arrays on.

constexpr uint32_t BYTES_PER_TEXEL = 4;  ///< Every array is GL_RGBA8.

constexpr uint32_t LEAST_SIDE = 4;  ///< An array with no map at all.

// The least power of two at or above @p n.
uint32_t powerAtLeast(uint32_t n) {
    uint32_t power = 1;
    while (power < n) power <<= 1;
    return power;
}

// The largest power of two below @p n, for @p n past one.
uint32_t powerBelow(uint32_t n) {
    uint32_t power = 1;
    while (power * 2 < n) power <<= 1;
    return power;
}

uint64_t chainTexels(const glm::uvec2& size) {
    uint64_t texels = 0;
    for (uint32_t level = 0; level < mipChainLength(size.x, size.y); ++level) {
        texels += uint64_t{mipExtent(size.x, level)} * mipExtent(size.y, level);
    }
    return texels;
}

} // namespace

GLLayerMaps::GLLayerMaps(Use use)
    : m_use(use) {}

GLLayerMaps::~GLLayerMaps() = default;

uint64_t GLLayerMaps::Array::oldest() const {
    if (layers.empty()) return 0;
    return std::min_element(layers.begin(), layers.end(), [](const Filled& a, const Filled& b) { return a.at < b.at; })->at;
}

uint32_t GLLayerMaps::layerCount(const Layers& layers) const {
    if (m_use == Use::Layers) return MaterialAsset::MAX_LAYERS;
    return powerAtLeast(static_cast<uint32_t>(layers.size()));
}

std::optional<GLLayerMaps::Work> GLLayerMaps::next(const Layers& layers) const {
    const uint32_t count = layerCount(layers);
    std::optional<Work> first;
    const auto offer = [&](const Work& work) {
        if (!first || work.last < first->last) first = work;
    };
    for (size_t a = 0; a < ARRAYS; ++a) {
        const glm::uvec2 size = sizeOf(a, layers);
        const bool begun = m_coming[a].isMade();
        const Array& filled = begun ? m_coming[a] : m_drawn[a];
        const bool sized = filled.texture.width() == size.x && filled.texture.height() == size.y && filled.layers.size() == count;
        if (!begun && !sized) {
            offer({a, std::nullopt, count * chainTexels(size), filled.oldest()});
            continue;
        }
        const uint64_t texels = chainTexels({filled.texture.width(), filled.texture.height()});
        for (uint32_t layer = 0; layer < filled.layers.size(); ++layer) {
            const Filled& held = filled.layers[layer];
            if (held.at == 0 || (!begun && held.uploads != uploadsOf(sourcesOf(a, layers, layer)))) offer({a, layer, texels, held.at});
        }
    }
    return first;
}

void GLLayerMaps::run(
    const Work& work,
    const Layers& layers,
    Vkm::OpenGL::ComputeShader& copy,
    float anisotropy,
    GLSpentTextures& spent
) {
    Array& drawn  = m_drawn[work.array];
    Array& coming = m_coming[work.array];
    if (!work.layer) {
        coming = make(work.array, layers, anisotropy);
        const glm::uvec2 size(coming.texture.width(), coming.texture.height());
        const glm::uvec2 largest = largestOf(work.array, layers);
        if (size != largest && !std::exchange(m_saidShrunk, true)) {
            LOG_WARNING(
                "%zu decal materials share one size: their maps are drawn at %u x %u, and the largest is %u x %u",
                layers.size(),
                size.x,
                size.y,
                largest.x,
                largest.y
            );
        }
        return;
    }
    Array& filled = coming.isMade() ? coming : drawn;
    const Sources sources = sourcesOf(work.array, layers, *work.layer);
    fillLayer(filled.texture, work.array, sources, *work.layer, copy);
    filled.layers[*work.layer] = {uploadsOf(sources), newUploadId()};
    Vkm::OpenGL::memoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    if (!coming.isFilled()) return;
    if (drawn.isMade()) spent.add(std::move(drawn.texture), std::move(drawn.colors));
    drawn = std::exchange(coming, {});
}

void GLLayerMaps::build(
    const Layers& layers,
    Vkm::OpenGL::ComputeShader& copy,
    float anisotropy,
    GLSpentTextures& spent
) {
    for (std::optional<Work> work = next(layers); work; work = next(layers)) run(*work, layers, copy, anisotropy, spent);
}

void GLLayerMaps::spend(GLSpentTextures& spent) {
    for (std::array<Array, ARRAYS>* arrays : {&m_drawn, &m_coming}) {
        for (Array& array : *arrays) {
            if (array.isMade()) spent.add(std::move(array.texture), std::move(array.colors));
            array = {};
        }
    }
}

bool GLLayerMaps::isFilled() const {
    return std::all_of(m_drawn.begin(), m_drawn.end(), [](const Array& array) { return array.isMade(); });
}

uint64_t GLLayerMaps::look() const {
    uint64_t look = FNV1A_OFFSET_BASIS;
    for (const Array& array : m_drawn) {
        for (const Filled& layer : array.layers) look = fnv1a64Words(&layer.at, 1, look);
    }
    return look;
}

GLLayerMaps::Held GLLayerMaps::mapsAt(uint32_t layer) const {
    const auto uploadsAt = [&](const Array& array) { return layer < array.layers.size() ? array.layers[layer].uploads : Uploads{}; };
    const Uploads color   = uploadsAt(m_drawn[COLOR]);
    const Uploads surface = uploadsAt(m_drawn[SURFACE]);
    return {color[0] != 0, surface[0] != 0, surface[1] != 0};
}

void GLLayerMaps::forget(uint32_t layer) {
    for (std::array<Array, ARRAYS>* arrays : {&m_drawn, &m_coming}) {
        for (Array& array : *arrays) {
            if (layer < array.layers.size()) array.layers[layer] = {};
        }
    }
}

void GLLayerMaps::setAnisotropy(float anisotropy) {
    for (std::array<Array, ARRAYS>* arrays : {&m_drawn, &m_coming}) {
        for (size_t a = 0; a < ARRAYS; ++a) {
            Array& array = (*arrays)[a];
            if (!array.isMade()) continue;
            Vkm::OpenGL::Sampling sampling = array.texture.sampling();
            sampling.maxAnisotropy = anisotropyFor(a == COLOR, anisotropy);
            array.texture.setSampling(sampling);
            array.colors.setSampling(sampling);
        }
    }
}

void GLLayerMaps::bind(const GLLayerMaps& neutral) const {
    for (size_t a = 0; a < ARRAYS; ++a) {
        const uint32_t unit  = m_use == Use::Layers ? LAYERS_UNITS[a] : DECALS_UNITS[a];
        const Array&   array = m_drawn[a].isMade() ? m_drawn[a] : neutral.m_drawn[a];
        if (array.colors.id() != 0) array.colors.bindSlot(unit);
        else                        array.texture.bindSlot(unit);
    }
}

GLLayerMaps::Sources GLLayerMaps::sourcesOf(size_t array, const Layers& layers, uint32_t layer) const {
    if (layer >= layers.size()) return {};
    const Layer& maps = layers[layer];
    if (array == SURFACE) return {maps.normal, maps.surface};
    // glTF's map holds no occlusion, and a decal's alpha is its shape.
    const bool occluded = m_use == Use::Layers && !maps.gltfSurface;
    return {maps.albedo, occluded ? maps.surface : Map{}};
}

GLLayerMaps::Uploads GLLayerMaps::uploadsOf(const Sources& sources) {
    const auto uploadOf = [](const Map& map) { return map.place.page ? map.upload : uint64_t{0}; };
    return {uploadOf(sources[0]), uploadOf(sources[1])};
}

glm::uvec2 GLLayerMaps::largestOf(size_t array, const Layers& layers) const {
    glm::uvec2 size(LEAST_SIDE);
    for (uint32_t layer = 0; layer < layers.size(); ++layer) {
        for (const Map& source : sourcesOf(array, layers, layer)) {
            if (!source.place.page) continue;
            size = glm::max(size, glm::uvec2(source.place.page->width(), source.place.page->height()));
        }
    }
    return size;
}

glm::uvec2 GLLayerMaps::sizeOf(size_t array, const Layers& layers) const {
    glm::uvec2 size = largestOf(array, layers);
    if (m_use == Use::Layers) return size;
    // Halved to a power of two until the array fits a page; a decal reads its map once across its box, so it holds detail up to this.
    while (glm::any(glm::greaterThan(size, glm::uvec2(LEAST_SIDE)))
           && uint64_t{layerCount(layers)} * chainTexels(size) * BYTES_PER_TEXEL > PAGE_BYTES) {
        size = glm::max(glm::uvec2(powerBelow(size.x), powerBelow(size.y)), glm::uvec2(LEAST_SIDE));
    }
    return size;
}

GLLayerMaps::Array GLLayerMaps::make(size_t array, const Layers& layers, float anisotropy) const {
    const glm::uvec2 size   = sizeOf(array, layers);
    const uint32_t   levels = mipChainLength(size.x, size.y);
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D_ARRAY,
        GL_RGBA8,
        size.x,
        size.y,
        layerCount(layers),
        levels
    };
    // A layer tiles across a mesh; a decal's map lies once across its box, so its edge must not bleed round.
    const GLenum wrap = m_use == Use::Layers ? GL_REPEAT : GL_CLAMP_TO_EDGE;
    Vkm::OpenGL::Sampling sampling;
    sampling.wrapS         = wrap;
    sampling.wrapT         = wrap;
    sampling.minFilter     = GL_LINEAR_MIPMAP_LINEAR;
    sampling.maxAnisotropy = anisotropyFor(array == COLOR, anisotropy);
    Array made;
    made.texture = Vkm::OpenGL::Texture("layer_maps", shape, sampling);
    made.layers.resize(shape.depth);
    // Written as sRGB bytes, sampled decoded: an image cannot be written as sRGB.
    if (array == COLOR) made.colors = Vkm::OpenGL::TextureView(
        "layer_maps_srgb",
        made.texture,
        GL_SRGB8_ALPHA8,
        0,
        levels,
        sampling
    );
    return made;
}

void GLLayerMaps::fillLayer(
    const Vkm::OpenGL::Texture& texture,
    size_t array,
    const Sources& sources,
    uint32_t layer,
    Vkm::OpenGL::ComputeShader& copy
) const {
    const Copy color = m_use == Use::Layers ? Copy::LayerColor : Copy::DecalColor;
    copy.setUniform1i("u_copy", static_cast<int>(array == COLOR ? color : Copy::Surface));
    copy.setUniform1i("u_layer", static_cast<int>(layer));
    const GLTexturePlace& first  = sources[0].place;
    const GLTexturePlace& second = sources[1].place;
    if (first.page) first.bind(GLBindings::LayerTextureSlots::COPY_FIRST);
    if (second.page) second.bind(GLBindings::LayerTextureSlots::COPY_SECOND);
    copy.setUniform1i("u_firstLayer", first.page ? static_cast<int>(first.layer) : -1);
    copy.setUniform1i("u_secondLayer", second.page ? static_cast<int>(second.layer) : -1);
    constexpr uint32_t TARGET_UNIT = 0;
    for (uint32_t level = 0; level < texture.shape().levels; ++level) {
        const uint32_t w = mipExtent(texture.width(), level);
        const uint32_t h = mipExtent(texture.height(), level);
        // The source level whose texels are this level's: a smaller map is read at its base.
        const auto lodOf = [&](const GLTexturePlace& place) {
            return place.page ? std::max(std::log2(static_cast<float>(place.page->width()) / static_cast<float>(w)), 0.0f) : 0.0f;
        };
        copy.setUniform1f("u_firstLod", lodOf(first));
        copy.setUniform1f("u_secondLod", lodOf(second));
        // The whole array is bound; the shader writes one layer.
        texture.bindImage(TARGET_UNIT, GL_WRITE_ONLY, level);
        namespace Groups = GLBindings::ComputeGroups;
        copy.dispatch(Groups::covering(w, Groups::IMAGE), Groups::covering(h, Groups::IMAGE));
    }
}

} // namespace Vkm::Engine
