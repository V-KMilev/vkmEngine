#include "asset/gl_layer_maps.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include <glm/gtc/type_ptr.hpp>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_texture_conversion.h"
#include "asset/gl_upload_id.h"
#include "base/fnv1a.h"
#include "convention/gl_bindings.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t ARRAY_UNITS[3] = {
    GLBindings::LayerTextureSlots::ALBEDO,
    GLBindings::LayerTextureSlots::NORMAL,
    GLBindings::LayerTextureSlots::SURFACE,
};  ///< The units the LAYERED programs read the arrays on, in the arrays' order.

uint64_t chainTexels(const glm::uvec2& size) {
    uint64_t texels = 0;
    for (uint32_t level = 0; level < mipChainLength(size.x, size.y); ++level) {
        texels += uint64_t{mipExtent(size.x, level)} * mipExtent(size.y, level);
    }
    return texels;
}

} // namespace

GLLayerMaps::GLLayerMaps()  = default;
GLLayerMaps::~GLLayerMaps() = default;

uint64_t GLLayerMaps::Array::oldest() const {
    return std::min_element(layers.begin(), layers.end(), [](const Filled& a, const Filled& b) { return a.at < b.at; })->at;
}

std::optional<GLLayerMaps::Work> GLLayerMaps::next(const Layers& layers) const {
    const std::array<Fill, ARRAYS> fills = fillsOf(layers);
    std::optional<Work> first;
    const auto offer = [&](const Work& work) {
        if (!first || work.last < first->last) first = work;
    };
    for (size_t a = 0; a < ARRAYS; ++a) {
        const glm::uvec2 size = sizeOf(fills[a]);
        const bool begun = m_coming[a].isMade();
        const Array& filled = begun ? m_coming[a] : m_drawn[a];
        if (!begun && (filled.texture.width() != size.x || filled.texture.height() != size.y)) {
            offer({a, std::nullopt, MaterialAsset::MAX_LAYERS * chainTexels(size), filled.oldest()});
            continue;
        }
        const uint64_t texels = chainTexels({filled.texture.width(), filled.texture.height()});
        for (uint32_t layer = 0; layer < MaterialAsset::MAX_LAYERS; ++layer) {
            const Filled& held = filled.layers[layer];
            if (begun ? held.at == 0 : isStale(held, fills[a], layer)) offer({a, layer, texels, held.at});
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
    const Fill fill = fillsOf(layers)[work.array];
    Array& drawn    = m_drawn[work.array];
    Array& coming   = m_coming[work.array];
    if (!work.layer) {
        coming = make(fill, anisotropyFor(fill.color, anisotropy));
        return;
    }
    Array& filled = coming.isMade() ? coming : drawn;
    fillLayer(filled.texture, fill, *work.layer, copy);
    filled.layers[*work.layer] = filledFrom(fill, *work.layer);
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

void GLLayerMaps::setAnisotropy(float anisotropy) {
    for (std::array<Array, ARRAYS>* arrays : {&m_drawn, &m_coming}) {
        for (size_t a = 0; a < ARRAYS; ++a) {
            Array& array = (*arrays)[a];
            if (!array.isMade()) continue;
            Vkm::OpenGL::Sampling sampling = array.texture.sampling();
            sampling.maxAnisotropy = anisotropyFor(a == 0, anisotropy);
            array.texture.setSampling(sampling);
            array.colors.setSampling(sampling);
        }
    }
}

void GLLayerMaps::bind(const GLLayerMaps& neutral) const {
    for (size_t a = 0; a < ARRAYS; ++a) {
        const Array& array = m_drawn[a].isMade() ? m_drawn[a] : neutral.m_drawn[a];
        if (array.colors.id() != 0) array.colors.bindSlot(ARRAY_UNITS[a]);
        else                        array.texture.bindSlot(ARRAY_UNITS[a]);
    }
}

std::array<GLLayerMaps::Fill, GLLayerMaps::ARRAYS> GLLayerMaps::fillsOf(const Layers& layers) {
    std::array<Fill, ARRAYS> fills{};
    Fill& albedo  = fills[0];
    Fill& normal  = fills[1];
    Fill& surface = fills[2];
    albedo.color    = true;
    normal.empty[0] = normal.empty[1] = 0.5f;
    for (size_t i = 0; i < layers.size(); ++i) {
        const Layer& layer = layers[i];
        albedo.sources[i]  = layer.albedo;
        albedo.copies[i]   = layer.albedo.place.page ? Copy::Albedo : Copy::Fill;
        normal.sources[i]  = layer.normal;
        normal.copies[i]   = layer.normal.place.page ? Copy::Normal : Copy::Fill;
        surface.sources[i] = layer.surface;
        surface.copies[i]  = !layer.surface.place.page ? Copy::Fill
            : layer.gltfSurface                     ? Copy::RoughnessMetallic
            : Copy::AoRoughnessMetallic;
    }
    return fills;
}

GLLayerMaps::Filled GLLayerMaps::filledFrom(const Fill& fill, uint32_t layer) {
    const Copy copy = fill.copies[layer];
    return {copy == Copy::Fill ? uint64_t{0} : fill.sources[layer].upload, copy, newUploadId()};
}

bool GLLayerMaps::isStale(const Filled& filled, const Fill& fill, uint32_t layer) {
    const Copy copy = fill.copies[layer];
    return filled.copy != copy || (copy != Copy::Fill && filled.upload != fill.sources[layer].upload);
}

glm::uvec2 GLLayerMaps::sizeOf(const Fill& fill) {
    glm::uvec2 size(4);
    for (const Map& source : fill.sources) {
        if (!source.place.page) continue;
        size = glm::max(size, glm::uvec2(source.place.page->width(), source.place.page->height()));
    }
    return size;
}

GLLayerMaps::Array GLLayerMaps::make(const Fill& fill, float anisotropy) {
    const glm::uvec2 size   = sizeOf(fill);
    const uint32_t   levels = mipChainLength(size.x, size.y);
    const Vkm::OpenGL::TextureShape shape = {
        GL_TEXTURE_2D_ARRAY,
        GL_RGBA8,
        size.x,
        size.y,
        MaterialAsset::MAX_LAYERS,
        levels
    };
    Vkm::OpenGL::Sampling tiled;
    tiled.wrapS         = GL_REPEAT;
    tiled.wrapT         = GL_REPEAT;
    tiled.minFilter     = GL_LINEAR_MIPMAP_LINEAR;
    tiled.maxAnisotropy = anisotropy;
    Array array;
    array.texture = Vkm::OpenGL::Texture("layer_maps", shape, tiled);
    // Written as sRGB bytes, sampled decoded: an image cannot be written as sRGB.
    if (fill.color) array.colors = Vkm::OpenGL::TextureView(
        "layer_maps_srgb",
        array.texture,
        GL_SRGB8_ALPHA8,
        0,
        levels,
        tiled
    );
    return array;
}

void GLLayerMaps::fillLayer(
    const Vkm::OpenGL::Texture& array,
    const Fill& fill,
    uint32_t layer,
    Vkm::OpenGL::ComputeShader& copy
) {
    const GLTexturePlace& source = fill.sources[layer].place;
    copy.setUniform4fv("u_fill", glm::make_vec4(fill.empty));
    if (source.page) source.bind(GLBindings::LayerTextureSlots::COPY_SOURCE);
    const float sourceWidth = source.page ? static_cast<float>(source.page->width()) : 1.0f;
    copy.setUniform1i("u_copy", static_cast<int>(fill.copies[layer]));
    copy.setUniform1i("u_sourceLayer", static_cast<int>(source.layer));
    copy.setUniform1i("u_layer", static_cast<int>(layer));
    constexpr uint32_t TARGET_UNIT = 0;
    for (uint32_t level = 0; level < array.shape().levels; ++level) {
        const uint32_t w = mipExtent(array.width(), level);
        const uint32_t h = mipExtent(array.height(), level);
        // The source level whose texels are this level's: a smaller map is read at its base.
        copy.setUniform1f("u_lod", std::max(std::log2(sourceWidth / static_cast<float>(w)), 0.0f));
        // The whole array is bound; the shader writes one layer.
        array.bindImage(TARGET_UNIT, GL_WRITE_ONLY, level);
        namespace Groups = GLBindings::ComputeGroups;
        copy.dispatch(Groups::covering(w, Groups::IMAGE), Groups::covering(h, Groups::IMAGE));
    }
}

} // namespace Vkm::Engine
